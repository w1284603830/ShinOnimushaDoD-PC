using System;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Effects;
using Microsoft.Win32;
using DodLauncher;

// v0.4.0 pages ("indigo cloth and blade light"): the home page sets the title in brush type beside the 3D game case.
internal sealed partial class RefinedWindow {
 FrameworkElement TitleBlock(double size){var a=Kai("鬼武者",size);var b=Kai("梦之曙光",size*.5);b.Margin=new Thickness(4,2,0,6);
  var line=Text("Dawn of Dreams",13,true);line.Margin=new Thickness(6,0,0,26);return Stack(a,b,line);}
 Grid ResponsivePair(double a,double b){var g=Split(a,b);if(narrow){g.ColumnDefinitions.Clear();g.ColumnDefinitions.Add(new ColumnDefinition());g.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});g.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});}return g;}
 // Phase colours: ghost-fire blue ready, gold pending, crimson problem, jade running.
 string PhaseColor{get{if(Contrast)return Ink;switch(Phase){case Phase.Ready:return "#8AD2FF";case Phase.Running:return "#7CC9A0";case Phase.NeedDisc:case Phase.NeedBuild:return "#D4AE62";default:return "#E0646B";}}}
 FrameworkElement StatusLine(string label,string value,FrameworkElement action=null,string detail=null){var g=new Grid{Margin=new Thickness(0,0,0,10)};g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(52)});g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});g.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
  var l=Kai(label,15,true);l.VerticalAlignment=VerticalAlignment.Center;Put(g,l);var v=Text(value,14);FrameworkElement shown=v;
  if(!string.IsNullOrEmpty(detail)){var d=Text(detail,11.5,true);d.TextWrapping=TextWrapping.NoWrap;d.TextTrimming=TextTrimming.CharacterEllipsis;d.ToolTip=detail;shown=Stack(v,d);}
  shown.VerticalAlignment=VerticalAlignment.Center;Put(g,shown,1);if(action!=null){action.Margin=new Thickness(12,0,0,0);action.VerticalAlignment=VerticalAlignment.Center;Put(g,action,2);}return g;}
 Button SmallButton(string label,Action action,string id){var b=Button(label,action,false,id);b.Padding=new Thickness(12,4,12,4);b.MinHeight=30;b.BorderBrush=Brush(Edge);b.BorderThickness=new Thickness(1);((TextBlock)b.Content).Foreground=Brush(Contrast?Ink:"#A9C8F0");return b;}
 // Home: the title in brush type, what the start action will do, the disc, the players and the picture; the 3D game
 // case on the right, where the blade light crosses behind it.
 FrameworkElement Home(){
  var p=new StackPanel();var pair=ResponsivePair(1,.92);var copy=new StackPanel{VerticalAlignment=VerticalAlignment.Center,Margin=new Thickness(6,narrow?8:30,narrow?0:24,12)};
  copy.Children.Add(TitleBlock(narrow?52:76));
  string headline=null;switch(Phase){case Phase.Missing:headline="找不到 source 文件夹：请完整解压下载的启动器压缩包。";break;case Phase.NeedDisc:headline="放入光盘即可开始：日版 Disc 1（Disc 2 可之后再放），或以日版为底的中文版。";break;case Phase.NeedBuild:headline=Model.EditionMismatch?"光盘版本与已编译的游戏不同（日版／中文版），需要重新准备游戏。":"首次使用：从你的光盘生成游戏程序并在本机编译（需要 Microsoft C++ 生成工具，约 20–60 分钟，只需一次）。";break;case Phase.Running:headline="游戏运行中。在游戏里长按 Esc 0.75 秒或 1P 手柄 START 1 秒打开菜单。";break;}
  if(headline!=null){var head=Text(headline,15);head.Foreground=Brush(PhaseColor);head.Margin=new Thickness(0,0,0,18);copy.Children.Add(head);}
  var list=new StackPanel();
  list.Children.Add(StatusLine("光盘",Model.DiscTitle,SmallButton(Model.HasDisc?"更换":"放入",()=>ChooseDisc(),"home-disc"),Model.DiscFiles));
  list.Children.Add(StatusLine("操作",Model.PlayersSummary,SmallButton("设置",()=>Select(PageControls),"home-controls")));
  list.Children.Add(StatusLine("画面",Model.DisplaySummary,SmallButton("设置",()=>Select(PageDisplay),"home-display")));
  if(LastExitCode!=int.MinValue&&LastExitCode!=0){var crash=StatusLine("上次","游戏异常退出，代码 0x"+LastExitCode.ToString("X8"),SmallButton("日志",()=>OpenLogs(),"home-logs"));copy.Children.Add(crash);}
  copy.Children.Add(new Border{Child=list,BorderBrush=Brush(Contrast?Ink:"#4E86D6"),BorderThickness=new Thickness(2,0,0,0),Padding=new Thickness(18,4,0,0),MaxWidth=560,HorizontalAlignment=HorizontalAlignment.Left});
  if(Phase==Phase.Ready){var hint=Text("游戏中长按 Esc 0.75 秒，或长按 1P 手柄 START 1 秒，可打开游戏内菜单。",12,true);hint.Margin=new Thickness(0,16,0,0);copy.Children.Add(hint);}
  Put(pair,copy);
  var right=new StackPanel{VerticalAlignment=VerticalAlignment.Center,Margin=new Thickness(0,narrow?12:0,0,0)};right.Children.Add(Cover(narrow?280:470));
  var slot=new StackPanel{Orientation=Orientation.Horizontal,HorizontalAlignment=HorizontalAlignment.Center,Margin=new Thickness(0,8,0,0)};slot.Children.Add(new Border{Width=6,Height=6,CornerRadius=new CornerRadius(3),Background=Brush(Model.HasDisc?(Contrast?Ink:"#8AD2FF"):(Contrast?Ink:"#D4AE62")),VerticalAlignment=VerticalAlignment.Center,Margin=new Thickness(0,0,8,0)});slot.Children.Add(Text(Model.HasDisc?(State.DiscMode==0?"PC 合盘已放入":"双盘已放入"):"还没有放入光盘",12,true));right.Children.Add(slot);
  Put(pair,right,narrow?0:1,narrow?1:0);p.Children.Add(pair);return p;}

 FrameworkElement BuildFooter(){var outer=new Grid{Margin=new Thickness(narrow?18:36,8,narrow?18:36,compact?9:20)};
  outer.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});outer.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
  Status=Text(Notice,12,true);Status.VerticalAlignment=VerticalAlignment.Center;Status.Margin=new Thickness(0,0,16,0);Status.Visibility=narrow&&compact?Visibility.Collapsed:Visibility.Visible;Put(outer,Status);
  // The one action of the current phase, on every page (settings save themselves).
  Launch=Button(PrimaryLabel,()=>PrimaryAction(),true,"launch");Launch.MinWidth=narrow?132:210;Launch.Padding=new Thickness(narrow?16:28,compact?8:13,narrow?16:28,compact?8:13);Launch.HorizontalContentAlignment=HorizontalAlignment.Center;Launch.VerticalAlignment=VerticalAlignment.Center;Launch.IsEnabled=Phase==Phase.Ready||Phase==Phase.NeedDisc||Phase==Phase.NeedBuild;Put(outer,Launch,1);
  launchGlow=null;if(!Contrast&&Launch.IsEnabled){launchGlow=new DropShadowEffect{Color=Color.FromRgb(0xC8,0x32,0x3C),BlurRadius=26,ShadowDepth=0,Opacity=0};Launch.Effect=launchGlow;}return outer;}

 FrameworkElement ResolutionPicker(){var values=Model.Sizes.Select(s=>s.Replace("x"," × ")).ToArray();var box=Combo("resolution",values,State.Resolution,v=>State.Resolution=v);box.IsEnabled=State.Mode==0;return box;}
 FrameworkElement DisplayPage(){var p=Stack(PageTitle("画面与声音","调整适合你的显示器和电脑的画面。设置会自动保存，下次启动游戏生效。"));
  p.Children.Add(Section("显示",Row("显示模式",Combo("mode",new[]{"窗口模式","无边框全屏","独占全屏"},State.Mode,v=>State.Mode=v,true)),Row("分辨率",ResolutionPicker(),State.Mode!=0?"全屏使用桌面分辨率；保留窗口尺寸":"窗口显示尺寸"),Row("画面比例",Combo("aspect",new[]{"原始 4:3","宽屏 16:9（扩展视野）"},State.Aspect,v=>State.Aspect=v),"界面与影片保持原始比例"),Row("显卡",Combo("gpu",Model.Gpus.Select(c=>c.Label).ToArray(),State.Gpu,v=>State.Gpu=v),"自动优先独立显卡")));
  p.Children.Add(Section("渲染",Row("内部渲染精度",Combo("render-profile",new[]{"按显卡自动选择","低配置（最高 1×）","均衡（最高 2×）","按显示分辨率与 SSAA"},State.RenderProfile,v=>State.RenderProfile=v),"限制倍率时关闭超采样和高清纹理预载；游戏内菜单可临时调整"),Row("SSAA 渲染倍率",Combo("ssaa",new[]{"1×（原始）","1.5×（增强）","2×（精细）"},State.Ssaa,v=>State.Ssaa=v)),Row("FXAA 品质",Combo("fxaa",new[]{"关闭","2X（轻度）","4X（均衡）","8X（增强）","16X（强效）"},State.Fxaa,v=>State.Fxaa=v),"可与 SSAA 同时启用")));
  p.Children.Add(Section("声音",Row("游戏音量",Slider("volume",State.Volume,v=>State.Volume=v),"0% 为静音")));return p;}

 // Controllers and keys. Keys save at once as before; devices, rumble and the in-game menu through Changed().
 FrameworkElement ControlsPage(){var p=Stack(PageTitle("操作","手柄、双人与键盘。按键修改即时保存。"));
  var pads=Pads.Describe();var list=new StackPanel();
  if(!Pads.Available)list.Children.Add(Text("启动器读取不到手柄（缺少 SDL2.dll）；游戏本身仍然支持手柄。",13,true));
  else if(pads.Count==0)list.Children.Add(Text("没有检测到手柄（插入后会自动识别）",13,true));
  for(int i=0;i<pads.Count;i++){string role=i==0?(State.P1Device==2?(State.P2Device==0?"2P":"未使用"):"1P"):i==1?(State.P1Device==2?"未使用":State.P2Device==0?"2P":"未使用"):"未使用";
   list.Children.Add(Text(role+"：" +pads[i].Name+"（"+(pads[i].Family==1?"PS 布局":pads[i].Family==3?"任天堂布局":"Xbox 布局")+"）",13,role=="未使用"));}
  p.Children.Add(Section("手柄与双人",Row("已连接的手柄",list,"Xbox、PS4、PS5，USB 或蓝牙，最多两个"),
   Row("1P 使用",Combo("p1-device",new[]{"自动（有手柄就用手柄）","手柄","键盘"},State.P1Device,v=>State.P1Device=v,true),"自动：没有手柄时用键盘"),
   Row("2P 使用",Combo("p2-device",new[]{"第二个手柄","键盘（2P 键位）","不使用"},State.P2Device,v=>State.P2Device=v,true),"双人分屏合作或「特典」双人对战使用；1P 用键盘时，2P 可用第一个手柄"),
   Row("手柄振动",Switch("rumble",State.Rumble,v=>State.Rumble=v)),
   Row("游戏内菜单",Switch("ingame-menu",State.InGameMenu,v=>State.InGameMenu=v),"长按 Esc 0.75 秒或 1P 手柄 START 1 秒：画面、控制器、运行信息、退出游戏")));
  if(Model.Warning!=null)p.Children.Add(Text(Model.Warning,13));
  var rows=new FrameworkElement[KeyboardSettings.Names.Length];for(int i=0;i<rows.Length;i++){int r=i;var pair=new Grid();pair.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});pair.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});
   for(int slot=0;slot<2;slot++){int c=slot;var choices=KeyboardSettings.Choices;var box=new ComboBox{ItemsSource=choices,SelectedItem=choices.FirstOrDefault(k=>k.Code==Model.Keyboard.Values[r,c]),MinHeight=42,FontSize=13*TextScale,Margin=new Thickness(c==1?6:0,0,0,0),ItemTemplate=WrappedTemplate()};Register("key-"+r+"-"+c,box);AutomationProperties.SetName(box,KeyboardSettings.Labels[r]+(c==0?" 主键":" 备用键"));bool restoring=false;
    box.SelectionChanged+=delegate{if(restoring||box.SelectedItem==null)return;var choice=(KeyChoice)box.SelectedItem;var draft=Model.Keyboard.Copy();draft.Values[r,c]=choice.Code;try{Model.SaveKeys(draft);if(Model.Keys2Cleared){Rebuild(false);SetNotice("键位已保存，下次启动游戏生效。2P 的相同按键已清空。");}else SetNotice("键位已保存，下次启动游戏生效。");}catch(Exception e){restoring=true;box.SelectedItem=choices.First(k=>k.Code==Model.Keyboard.Values[r,c]);restoring=false;ShowError(e);}};
    Put(pair,box,c);}
   rows[i]=Row(KeyboardSettings.Labels[i],pair,KeyboardSettings.Pads[i]);}
  p.Children.Add(Section("1P 键盘 · 主键 / 备用键",rows));p.Children.Add(Button("恢复 1P 默认键位",()=>{Model.SaveKeys(new KeyboardSettings());Rebuild(false);SetNotice("1P 默认键位已保存。");},false,"default-keys"));
  if(Model.Warning2!=null){var w2=Text(Model.Warning2,13);w2.Margin=new Thickness(0,18,0,0);p.Children.Add(w2);}
  var rows2=new FrameworkElement[Player2Keys.Count];for(int i=0;i<rows2.Length;i++){int r=i;var pair=new Grid();pair.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});pair.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});
   for(int slot=0;slot<2;slot++){int c=slot;var choices=KeyboardSettings.Choices;var box=new ComboBox{ItemsSource=choices,SelectedItem=choices.FirstOrDefault(k=>k.Code==Model.Keyboard2.Values[r,c]),MinHeight=42,FontSize=13*TextScale,Margin=new Thickness(c==1?6:0,0,0,0),ItemTemplate=WrappedTemplate()};Register("key2-"+r+"-"+c,box);AutomationProperties.SetName(box,"2P "+KeyboardSettings.Labels[r]+(c==0?" 主键":" 备用键"));bool restoring=false;
    box.SelectionChanged+=delegate{if(restoring||box.SelectedItem==null)return;var choice=(KeyChoice)box.SelectedItem;var draft=Model.Keyboard2.Copy();draft.Values[r,c]=choice.Code;try{Model.SaveKeys2(draft);SetNotice("2P 键位已保存，下次启动游戏生效。");}catch(Exception e){restoring=true;box.SelectedItem=choices.First(k=>k.Code==Model.Keyboard2.Values[r,c]);restoring=false;ShowError(e);}};
    Put(pair,box,c);}
   rows2[i]=Row(KeyboardSettings.Labels[i],pair,i<16?KeyboardSettings.Pads[i]:null);}
  var second=Section("2P 键盘 · 主键 / 备用键",rows2);second.Margin=new Thickness(0,18,0,18);p.Children.Add(second);
  p.Children.Add(Button("恢复 2P 默认键位",()=>{var d=new Player2Keys();d.ClearTaken(Model.Keyboard);Model.SaveKeys2(d);Rebuild(false);SetNotice("2P 默认键位已保存。");},false,"default-keys2"));return p;}

 FrameworkElement DiscPage(){var p=Stack(PageTitle("光盘与资源","放入光盘镜像，安装高清纹理。"));
  var choose=Button("放入光盘（自动识别）",()=>ChooseDisc(),false,"disc-choose");choose.BorderBrush=Brush(Accent);choose.BorderThickness=new Thickness(1);choose.HorizontalAlignment=HorizontalAlignment.Left;
  var rows=new StackPanel();rows.Children.Add(Row("光盘模式",Combo("disc-mode",new[]{"PC 合盘","双盘模式"},State.DiscMode,v=>State.DiscMode=v,true)));
  if(State.DiscMode==0){rows.Children.Add(DiscRow("DVD9 合盘",Model.DiscMerged,v=>Model.DiscMerged=v,"disc-merged"));rows.Children.Add(Text("两张盘的内容位于同一个镜像，无需换盘。",12,true));}
  else{rows.Children.Add(DiscRow("Disc A",Model.DiscA,v=>Model.DiscA=v,"disc-a"));rows.Children.Add(DiscRow("Disc B",Model.DiscB,v=>Model.DiscB=v,"disc-b"));rows.Children.Add(Text("游戏按剧情自动换盘。首次启动需要 Disc A。",12,true));}
  var tools=new StackPanel{Margin=new Thickness(0,14,0,0)};tools.Children.Add(choose);rows.Children.Add(tools);
  var need=Text(Setup.Requirement,12,true);need.Margin=new Thickness(0,12,0,0);rows.Children.Add(need);
  if(Model.DiscEdition.Length>0)rows.Children.Add(Text("已识别："+Setup.EditionLabel(Model.DiscEdition),12,true));
  p.Children.Add(Section("光盘",rows));
  p.Children.Add(Section("游戏程序",Row("状态",Text(Model.HasGame?"已编译"+(Model.BuiltEdition.Length>0?"（"+Setup.EditionLabel(Model.BuiltEdition)+"）":""):"尚未准备",14)),Row("重新准备",Button("从光盘重新生成并编译",()=>RunSetup(),false,"setup-again"),"更换光盘版本或更新启动器后使用"),Row("编译缓存",Button("删除编译缓存",()=>CleanBuildCache(),false,"setup-clean"),"游戏可正常启动后可删除，约可释放数 GB；之后重新准备会较慢")));
  var hd=new WrapPanel();hd.Children.Add(Switch("hd",State.HD,v=>State.HD=v));var install=Button("安装高清纹理包",()=>ChooseTextures(),false,"hd-install");install.Margin=new Thickness(12,0,0,0);hd.Children.Add(install);
  p.Children.Add(Section("资源",Row("高清纹理",hd,"保留中文素材"),Row("启动文件",Text(Model.BootReady?"已准备（game\\discA）":"首次放入 PC 合盘或 Disc A 时自动准备",14))));
  if(Controls.ContainsKey("hd")){Controls["hd"].IsEnabled=Model.HasHd;Controls["hd"].ToolTip=Model.HasHd?"已安装高清纹理":"尚未安装，请选择 ZIP 纹理包";}return p;}
 FrameworkElement DiscRow(string title,string value,Action<string> setter,string id){var g=new Grid();g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});g.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
  var edit=new TextBox{Text=value??"",Background=Brush(Field),Foreground=Brush(Ink),BorderBrush=Brush(Edge),BorderThickness=new Thickness(1),Padding=new Thickness(9),VerticalContentAlignment=VerticalAlignment.Center,MinHeight=42,FontSize=13*TextScale};edit.TextChanged+=delegate{setter(edit.Text);Changed();};Register(id,edit);AutomationProperties.SetName(edit,title+" 镜像路径");Put(g,edit);
  var browse=Button("选择",()=>{var d=new OpenFileDialog{Filter="ISO 镜像 (*.iso)|*.iso",Title="选择 "+title};if(d.ShowDialog(this)==true)edit.Text=d.FileName;});browse.Padding=new Thickness(10,8,10,8);browse.Margin=new Thickness(6,0,0,0);Put(g,browse,1);
  bool ok=value!=null&&value.Trim().Length>0&&File.Exists(Model.Resolve(value));return Row(title,g,value==null||value.Trim().Length==0?"未放入":ok?"已找到":"找不到这个文件");}

 FrameworkElement MemoryPage(){var p=Stack(PageTitle("记忆卡","导入前检查格式，替换前保留备份。"));var title=Text("导入已有进度",23);title.Margin=new Thickness(0,8,0,12);var desc=Text("选择别人分享的存档 ZIP 或文件夹。\n导入时自动备份当前存档。",14,true);desc.Margin=new Thickness(0,0,0,22);var actions=new WrapPanel();actions.Children.Add(Button("选择 ZIP",()=>ChooseSave(true),true,"import-file"));var folder=Button("选择文件夹",()=>ChooseSave(false),false,"import-folder");folder.Margin=new Thickness(8,0,0,0);actions.Children.Add(folder);p.Children.Add(Section("记忆卡",title,desc,actions));p.Children.Add(Section("保护进度",Row("导入前自动备份",Text("始终开启",14)),Button("查看备份",()=>OpenBackups(),false,"save-backups")));return p;}
 FrameworkElement AboutPage(){var p=Stack(PageTitle("关于","鬼武者:梦之曙光 · PC 启动器"));
  p.Children.Add(Section("启动器",Row("动态效果",Combo("motion",new[]{"关闭","轻柔","丰富"},MotionLevel,v=>{SetMotion(v);}),"自动遵循 Windows 动画设置；最小化时暂停"),Row("启动后关闭启动器",Switch("close-after-launch",State.CloseAfterLaunch,v=>State.CloseAfterLaunch=v),"关闭时启动器会在游戏退出后回到前台"),Row("运行日志",Button("打开 logs 文件夹",()=>OpenLogs(),false,"open-logs"),"游戏日志、诊断包与崩溃记录")));
  p.Children.Add(Section("版本信息",Row("当前版本",Text(DodLauncher.Version.Text,14)),Row("界面语言",Text("简体中文",14)),Row("游戏资源",Text(Model.Summary,14)),Row("制作与发布",Text("启动器及游戏反编译工程由 she39 制作并发布。",14))));
  p.Children.Add(Section("作品说明",Text("原作、角色、美术与相关商标归各自权利人所有。本项目为社区制作的 PC 适配与体验改进工程，与原作权利方无官方关联。",14),Text("界面取材自原作封面的深蓝与刀光；游戏盒依据原版封面制作。",13,true)));return p;}
}
