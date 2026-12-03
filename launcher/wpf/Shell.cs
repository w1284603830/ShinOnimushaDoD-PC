using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Threading;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Effects;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using System.Windows.Shell;
using PathShape=System.Windows.Shapes.Path;
[assembly:TargetFramework(".NETFramework,Version=v4.8")]
[assembly:AssemblyTitle("鬼武者:梦之曙光 · PC 启动器")]
[assembly:AssemblyVersion("0.5.0.0")]

// v0.4.0 (2026-11-24): the shell rewritten around one launch flow (Flow.cs), settings saved as they change
// (DodModel.Save), controller navigation (Gamepad.cs) and a single launcher instance, in a new look the user asked for:
// "indigo cloth and blade light" (the cover's blue and its sword, Soki the Blue Demon). Indigo grounds, silver text,
// hanada blue for choices, ghost-fire blue for focus, the logo's crimson only on the start action; kai (brush) type for
// titles after the cover's calligraphy; tall tanzaku tabs with vertical labels. Only the 3D game case is kept.
internal sealed class DemoState {
 internal int Mode=1,Resolution=1,Aspect=1,Fxaa=2,Ssaa,DiscMode,Gpu,RenderProfile;
 internal bool HD=true,Rumble=true,CloseAfterLaunch;
 // dod.ini p1_device (0 auto / 1 gamepad / 2 keyboard), p2_device (0 gamepad / 1 keyboard / 2 off), ingame_menu.
 internal int P1Device,P2Device;internal bool InGameMenu=true;
 internal double Volume=75;
}

internal sealed class FieldRow:Panel {
 internal readonly FrameworkElement Label,Editor;
 bool stacked; double left;
 internal FieldRow(FrameworkElement label,FrameworkElement editor){Label=label;Editor=editor;Children.Add(label);Children.Add(editor);Margin=new Thickness(0,9,0,9);}
 protected override Size MeasureOverride(Size available){double w=double.IsInfinity(available.Width)?600:Math.Max(0,available.Width);stacked=w<520;left=stacked?w:Math.Min(250,w*.43);Label.Measure(new Size(Math.Max(0,left-(stacked?0:24)),double.PositiveInfinity));Editor.Measure(new Size(stacked?w:Math.Max(0,w-left),double.PositiveInfinity));return new Size(w,stacked?Label.DesiredSize.Height+8+Editor.DesiredSize.Height:Math.Max(Label.DesiredSize.Height,Editor.DesiredSize.Height));}
 protected override Size ArrangeOverride(Size size){if(stacked){Label.Arrange(new Rect(0,0,size.Width,Label.DesiredSize.Height));Editor.Arrange(new Rect(0,Label.DesiredSize.Height+8,size.Width,Editor.DesiredSize.Height));}else{Label.Arrange(new Rect(0,Math.Max(0,(size.Height-Label.DesiredSize.Height)/2),left-24,Label.DesiredSize.Height));Editor.Arrange(new Rect(left,0,Math.Max(0,size.Width-left),size.Height));}return size;}
}

internal sealed partial class RefinedWindow:Window {
 // Pages by index (the plugin page keeps 6); the rail shows them in RailOrder.
 internal const int PageHome=0,PageDisplay=1,PageControls=2,PageDisc=3,PageMemory=4,PageAbout=5;
 static readonly int[] RailOrder={PageHome,PageDisplay,PageControls,PageDisc,PageMemory,PageAbout};
 static readonly string[] PageNames={"游戏","画面与声音","操作","光盘与资源","记忆卡","关于"};
 // The rail's vertical labels (short names; the page titles use PageNames).
 static readonly string[] TabNames={"游戏","画面","操作","光盘","记忆卡","关于"};
 internal int Design=3,Page; internal bool Motion=true,ForceContrast,HideArt,LongCopy,HasHd;
 internal double TextScale=1; internal bool Testing;
 internal Grid Root;internal ScrollViewer Body;internal Button Launch;internal FrameworkElement ContentSurface;
 internal readonly Dictionary<string,Control> Controls=new Dictionary<string,Control>();
 internal readonly DemoState State=new DemoState(); internal readonly DodModel Model;
 internal TextBlock Status;
 internal string Notice="设置已载入";
 readonly double[] scroll={0,0,0,0,0,0,0}; readonly Dictionary<string,BitmapSource> images=new Dictionary<string,BitmapSource>();
 bool compact,narrow,busy,queued; int viewBand=-1; FrameworkElement header,footer;
 internal bool Contrast{get{return ForceContrast||SystemParameters.HighContrast;}}
 // Tokens: shirogane (silver) text, nibi (grey) secondary, indigo sheets, hanada (light indigo) for choices, ghost-fire
 // blue for focus, the logo's crimson for the start action.
 internal string Ink{get{return Contrast?SystemColors.WindowTextColor.ToString():"#DCE3EC";}}
 internal string Muted{get{return Contrast?SystemColors.WindowTextColor.ToString():"#8C97A8";}}
 internal string Surface{get{return Contrast?SystemColors.WindowColor.ToString():"#C0122039";}}
 internal string Field{get{return Contrast?SystemColors.WindowColor.ToString():"#182742";}}
 internal string Edge{get{return Contrast?SystemColors.WindowTextColor.ToString():"#2F4469";}}
 internal string Accent{get{return Contrast?SystemColors.HighlightColor.ToString():"#4E86D6";}}
 internal string FocusInk{get{return Contrast?SystemColors.HighlightColor.ToString():"#8AD2FF";}}
 internal string Crimson{get{return Contrast?SystemColors.HighlightColor.ToString():"#A3262E";}}
 static readonly FontFamily KaiFace=new FontFamily("KaiTi, STKaiti, DFKai-SB, Microsoft YaHei UI");
 // Display text in kai (brush) type.
 internal TextBlock Kai(string s,double size,bool muted=false){var t=Text(s,size,muted);t.FontFamily=KaiFace;t.LineHeight=size*TextScale*1.3;return t;}
 internal static SolidColorBrush Brush(string s){var b=(SolidColorBrush)new BrushConverter().ConvertFromString(s);b.Freeze();return b;}
 internal RefinedWindow(string folder){Model=new DodModel(folder,State);MotionLevel=Model.MotionLevel;HasHd=Model.HasHd;Notice=Model.Warning??Model.Warning2??"设置已载入";Title="鬼武者:梦之曙光 · PC 启动器 v"+DodLauncher.Version.Text;Width=1220;Height=790;MinWidth=360;MinHeight=300;WindowStyle=WindowStyle.None;ResizeMode=ResizeMode.CanResize;Background=Brush("#0A1222");WindowChrome.SetWindowChrome(this,new WindowChrome{CaptionHeight=48,ResizeBorderThickness=new Thickness(6),CornerRadius=new CornerRadius(0),GlassFrameThickness=new Thickness(0),UseAeroCaptionButtons=false});WindowStartupLocation=WindowStartupLocation.CenterScreen;FontFamily=new FontFamily("Microsoft YaHei UI, Segoe UI");UseLayoutRounding=true;SnapsToDevicePixels=true;
  SourceInitialized+=delegate{if(!Testing){var source=HwndSource.FromHwnd(new WindowInteropHelper(this).Handle);source.AddHook(WindowMessage);ClampToMonitor();}};
  Loaded+=delegate{Rebuild(false);SetupMotion();StartFlow();};SizeChanged+=delegate{int band=Band();if(band!=viewBand&&!queued){queued=true;Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(delegate{queued=false;if(IsLoaded&&band!=viewBand)Rebuild(false);}));}};
  SystemParameters.StaticPropertyChanged+=SystemChanged;Closed+=delegate{SystemParameters.StaticPropertyChanged-=SystemChanged;StopMotion();StopFlow();};Closing+=OnClosing;
  PreviewKeyDown+=delegate(object s,KeyEventArgs e){if(e.Key==Key.Escape&&Page!=PageHome&&!(Keyboard.FocusedElement is ComboBoxItem)){Select(PageHome);e.Handled=true;}};
 }
 void SystemChanged(object sender,PropertyChangedEventArgs e){if(e.PropertyName=="HighContrast"||e.PropertyName=="ClientAreaAnimation")Dispatcher.BeginInvoke(new Action(delegate{if(IsLoaded)Rebuild(false);}));}
 int Band(){return (ActualWidth<760?1:ActualWidth<1020?2:3)+(ActualHeight<480?10:0);}
 internal TextBlock Text(string s,double size=14,bool muted=false){return new TextBlock{Text=s,FontSize=size*TextScale,Foreground=Brush(muted?Muted:Ink),TextWrapping=TextWrapping.Wrap,LineHeight=size*TextScale*1.48};}
 static StackPanel Stack(params UIElement[] items){var p=new StackPanel();foreach(var i in items)p.Children.Add(i);return p;}
 static Grid Split(double a,double b){var g=new Grid();g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(a,GridUnitType.Star)});g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(b,GridUnitType.Star)});return g;}
 static void Put(Grid grid,UIElement e,int col=0,int row=0){Grid.SetColumn(e,col);Grid.SetRow(e,row);grid.Children.Add(e);}
 internal FrameworkElement Header{get{return header;}}internal FrameworkElement Footer{get{return footer;}}
 internal void Select(int page){if(Body!=null)scroll[Page]=Body.VerticalOffset;Page=page;Rebuild(true,false);}
 internal void Rebuild(bool animate,bool keep=true){if(busy)return;busy=true;try{
  string focused=null;foreach(var c in Controls)if(c.Value.IsKeyboardFocusWithin)focused=c.Key;
  if(keep&&Body!=null)scroll[Page]=Body.VerticalOffset;
  viewBand=Band();narrow=ActualWidth<760;compact=ActualHeight<480;Controls.Clear();hoverButtons.Clear();Resources=LoadStyles();
  Root=new Grid{ClipToBounds=true};Backdrop=new BladeBackdrop(Contrast,Page==PageHome);Root.Children.Add(Backdrop);CoverView=null;Content=Root;
  var shell=new Grid();shell.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});shell.RowDefinitions.Add(new RowDefinition{Height=new GridLength(1,GridUnitType.Star)});shell.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});Root.Children.Add(shell);
  header=BuildHeader();Put(shell,header);
  var middle=new Grid();Put(shell,middle,0,1);bool rail=!narrow;
  if(rail){middle.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(compact?72:96)});middle.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});var nav=Nav(true);nav.Margin=new Thickness(compact?10:20,compact?6:18,0,0);Put(middle,new ScrollViewer{Content=nav,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Auto});}
  Body=new ScrollViewer{HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,Padding=new Thickness(narrow?20:36,compact?8:24,narrow?20:36,20),CanContentScroll=false};Put(middle,Body,rail?1:0);AutomationProperties.SetName(Body,"可滚动的页面内容");
  ContentSurface=BuildPage(Page);Body.Content=ContentSurface;
  footer=BuildFooter();Put(shell,footer,0,2);
  Root.IsEnabled=!Model.Busy;Root.UpdateLayout();Body.ScrollToVerticalOffset(scroll[Page]);
  if(focused!=null&&Controls.ContainsKey(focused)){var c=Controls[focused];Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(delegate{if(c.IsVisible){c.Focus();c.BringIntoView();}}));}
  ConfigureMotion();
  if(animate&&EffectiveMotion){var tr=new TranslateTransform();ContentSurface.RenderTransform=tr;tr.BeginAnimation(TranslateTransform.YProperty,new DoubleAnimation(12,0,TimeSpan.FromMilliseconds(300)){EasingFunction=new CubicEase{EasingMode=EasingMode.EaseOut},FillBehavior=FillBehavior.Stop});ContentSurface.BeginAnimation(UIElement.OpacityProperty,new DoubleAnimation(0,1,TimeSpan.FromMilliseconds(240)){FillBehavior=FillBehavior.Stop});}
 }finally{busy=false;}}
 // While the game runs the settings pages are read-only: the game's own menu changes them then, and the launcher reads
 // dod.ini again when the game has exited (Flow.cs).
 FrameworkElement BuildPage(int page){FrameworkElement p=page==PageHome?Home():page==PageDisplay?DisplayPage():page==PageControls?ControlsPage():page==PageDisc?DiscPage():page==PageMemory?MemoryPage():AboutPage();
  if(page==PageHome||page==PageAbout||Phase!=Phase.Running)return p;
  p.IsEnabled=false;var note=Text("游戏运行中：在游戏里长按 Esc 0.75 秒或 1P 手柄 START 1 秒打开菜单调整；退出游戏后可在这里修改。",13);note.Margin=new Thickness(0,0,0,16);return Stack(note,p);}
 ResourceDictionary LoadStyles(){using(var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream("Controls.xaml"))using(var reader=new StreamReader(stream)){
  string x=reader.ReadToEnd();var colors=new Dictionary<string,string>{
   {"Ink",Ink},{"Surface",Surface},{"Field",Field},{"Edge",Edge},{"Accent",Accent},{"Focus",FocusInk},
   {"Hover",Contrast?SystemColors.ControlColor.ToString():"#24406E"},
   {"Selected",Contrast?SystemColors.ControlColor.ToString():"#2B4F8E"},
   {"Track","#4E86D6"},{"KnobOn","#F2F6FA"},
   {"KnobOff","#8C97A8"},{"TrackOff","#22324F"}
  };if(Contrast){colors["Track"]=SystemColors.HighlightColor.ToString();colors["KnobOn"]=SystemColors.HighlightTextColor.ToString();colors["TrackOff"]=SystemColors.ControlDarkColor.ToString();colors["KnobOff"]=SystemColors.WindowColor.ToString();}foreach(var color in colors)x=x.Replace("__"+color.Key+"__",color.Value);return (ResourceDictionary)XamlReader.Parse(x);
 }}
 internal Button Button(string label,Action action,bool primary=false,string id=null){var t=Text(label,14);var b=new Button{Content=t,Padding=new Thickness(20,11,20,11),MinHeight=42,Background=Brush(primary?Crimson:"Transparent"),BorderBrush=Brush("Transparent"),BorderThickness=new Thickness(2),Cursor=Cursors.Hand,HorizontalContentAlignment=HorizontalAlignment.Left};if(primary){t.Foreground=Brush(Contrast?SystemColors.HighlightTextColor.ToString():"#FFF1EE");t.FontFamily=KaiFace;t.FontSize=18*TextScale;}
  var style=new Style(typeof(Button),(Style)Resources[typeof(Button)]);var template=new ControlTemplate(typeof(Button));var edge=new FrameworkElementFactory(typeof(Border));edge.Name="Edge";edge.SetValue(Border.CornerRadiusProperty,new CornerRadius(4));foreach(var prop in new[]{Border.BackgroundProperty,Border.BorderBrushProperty,Border.BorderThicknessProperty,Border.PaddingProperty})edge.SetBinding(prop,new Binding(prop.Name){RelativeSource=RelativeSource.TemplatedParent});var presenter=new FrameworkElementFactory(typeof(ContentPresenter));presenter.SetBinding(FrameworkElement.HorizontalAlignmentProperty,new Binding("HorizontalContentAlignment"){RelativeSource=RelativeSource.TemplatedParent});presenter.SetValue(FrameworkElement.VerticalAlignmentProperty,VerticalAlignment.Center);edge.AppendChild(presenter);template.VisualTree=edge;
  var hover=new Trigger{Property=UIElement.IsMouseOverProperty,Value=true};hover.Setters.Add(new Setter(UIElement.OpacityProperty,.84,"Edge"));template.Triggers.Add(hover);var focus=new Trigger{Property=UIElement.IsKeyboardFocusWithinProperty,Value=true};focus.Setters.Add(new Setter(Border.BorderBrushProperty,Brush(FocusInk),"Edge"));template.Triggers.Add(focus);var disabled=new Trigger{Property=UIElement.IsEnabledProperty,Value=false};disabled.Setters.Add(new Setter(UIElement.OpacityProperty,.48,"Edge"));template.Triggers.Add(disabled);var press=new Trigger{Property=System.Windows.Controls.Button.IsPressedProperty,Value=true};press.Setters.Add(new Setter(UIElement.OpacityProperty,.63,"Edge"));template.Triggers.Add(press);style.Setters.Add(new Setter(Control.TemplateProperty,template));b.Style=style;
  HookHover(b);b.Click+=delegate{try{action();}catch(Exception e){ShowError(e);}};AutomationProperties.SetName(b,label);if(id!=null)Register(id,b);return b;}
 void Register(string id,Control c){Controls[id]=c;AutomationProperties.SetAutomationId(c,id);c.FontSize=14*TextScale;}
 FrameworkElement BuildHeader(){var wrap=new StackPanel();
  var caption=new Grid{Background=Brush(Contrast?SystemColors.WindowColor.ToString():"#00000000"),MinHeight=48};caption.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(1,GridUnitType.Star)});caption.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});caption.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
  var title=Kai(narrow?"梦之曙光":"鬼武者：梦之曙光",15,true);title.VerticalAlignment=VerticalAlignment.Center;title.Margin=new Thickness(22,0,8,0);Put(caption,title);
  var edition=Text((Pads.Available?"可用手柄操作　　":"")+"v"+DodLauncher.Version.Text,11,true);edition.VerticalAlignment=VerticalAlignment.Center;edition.Margin=new Thickness(12,0,12,0);Put(caption,edition,1);
  var controls=new StackPanel{Orientation=Orientation.Horizontal,Margin=new Thickness(narrow?2:16,0,4,0)};string[] labels={"最小化","最大化或还原","关闭"};for(int i=0;i<3;i++){int k=i;var b=Button(labels[i],()=>{if(k==0)SystemCommands.MinimizeWindow(this);else if(k==1){if(WindowState==WindowState.Maximized)SystemCommands.RestoreWindow(this);else SystemCommands.MaximizeWindow(this);}else SystemCommands.CloseWindow(this);});b.Width=narrow?32:44;b.MinHeight=46;b.Padding=new Thickness(0);b.Content=WindowGlyph(i);b.HorizontalContentAlignment=HorizontalAlignment.Center;b.ToolTip=labels[i];b.Focusable=false;WindowChrome.SetIsHitTestVisibleInChrome(b,true);AutomationProperties.SetAutomationId(b,"window-"+i);controls.Children.Add(b);}Put(caption,controls,2);wrap.Children.Add(caption);
  if(narrow){var nav=Nav(false);nav.Margin=new Thickness(14,compact?3:12,14,compact?2:3);wrap.Children.Add(nav);}return wrap;
 }
 FrameworkElement WindowGlyph(int n){string d=n==0?"M1,8 L13,8":n==1?"M2,2 L12,2 L12,12 L2,12 Z":"M2,2 L12,12 M12,2 L2,12";return new PathShape{Data=Geometry.Parse(d),Stroke=Brush(Ink),StrokeThickness=1,Width=13,Height=13,Stretch=Stretch.None};}
 // The rail: each entry a label over a small Latin sub-label (as the in-game menu's rail); the current one is filled.
 FrameworkElement Nav(bool vertical){
  if(narrow&&compact){var names=RailOrder.Select(i=>PageNames[i]).ToArray();var c=new ComboBox{ItemsSource=names,SelectedIndex=Array.IndexOf(RailOrder,Page),MinHeight=34,FontSize=14*TextScale};Register("nav-select",c);AutomationProperties.SetName(c,"选择页面");c.SelectionChanged+=delegate{int page=c.SelectedIndex>=0?RailOrder[c.SelectedIndex]:Page;if(page!=Page)Select(page);};return c;}
  Panel p=vertical?(Panel)new StackPanel():new WrapPanel();
  foreach(int i in RailOrder){int page=i;var b=Button(PageNames[i],()=>Select(page),false,"nav-"+i);bool current=i==Page;
   if(vertical){
    // A tanzaku: the label set vertically, one character per line; the current one is an indigo strip under a
    // ghost-fire cap.
    var label=Kai(string.Join("\n",TabNames[i].ToCharArray()),compact?14:17,!current);label.TextAlignment=TextAlignment.Center;label.LineHeight=(compact?16:20)*TextScale;label.LineStackingStrategy=LineStackingStrategy.BlockLineHeight;label.HorizontalAlignment=HorizontalAlignment.Center;
    b.Content=label;b.Width=compact?40:52;b.Padding=new Thickness(0,compact?6:14,0,compact?6:14);b.Margin=new Thickness(0,0,0,compact?4:8);b.HorizontalContentAlignment=HorizontalAlignment.Center;b.HorizontalAlignment=HorizontalAlignment.Left;
    if(current){b.Background=Brush(Contrast?SystemColors.HighlightColor.ToString():"#24406F");b.BorderBrush=Brush(FocusInk);b.BorderThickness=new Thickness(0,3,0,0);label.Foreground=Brush(Contrast?SystemColors.HighlightTextColor.ToString():"#F2F6FA");}}
   else{b.Padding=new Thickness(14,compact?4:9,14,compact?4:9);b.MinHeight=compact?30:38;b.Margin=new Thickness(0,0,6,6);var label=(TextBlock)b.Content;label.FontFamily=KaiFace;label.FontSize=16*TextScale;
    if(current){b.Background=Brush(Contrast?SystemColors.HighlightColor.ToString():"#24406F");b.BorderBrush=Brush(FocusInk);b.BorderThickness=new Thickness(0,0,0,2);label.Foreground=Brush(Contrast?SystemColors.HighlightTextColor.ToString():"#F2F6FA");}else label.Foreground=Brush(Muted);}
   p.Children.Add(b);}
  return p;}
 internal void SetNotice(string text){Notice=text;if(Status!=null)Status.Text=text;}

 // ------------------------------------------------------------------ settings: saved as they change
 DispatcherTimer saveTimer;
 // A setting changed: save shortly after the last edit (several quick edits make one write).
 internal void Changed(){if(saveTimer==null){saveTimer=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(350)};saveTimer.Tick+=delegate{saveTimer.Stop();SaveNow();};}saveTimer.Stop();saveTimer.Start();SetNotice("正在保存…");}
 internal void FlushSave(){if(saveTimer!=null&&saveTimer.IsEnabled){saveTimer.Stop();SaveNow();}}
 void SaveNow(){try{var changed=Model.Save();SetNotice(changed.Count==0?"设置未变动":"设置已保存 · 下次启动游戏生效");}catch(Exception e){ShowError(e);}}

 FrameworkElement Picture(string resource,double height){if(HideArt)return new Border{Height=height,Background=Brush(Surface),CornerRadius=new CornerRadius(12),Child=Text("鬼武者:梦之曙光",24),Padding=new Thickness(24)};
  BitmapSource img; if(!images.TryGetValue(resource,out img)){try{using(var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream(resource)){if(stream==null)throw new IOException("Missing art");var b=new BitmapImage();b.BeginInit();b.StreamSource=stream;b.CacheOption=BitmapCacheOption.OnLoad;b.EndInit();b.Freeze();img=b;images[resource]=img;}}catch{return new Border{Height=height,Child=Text("鬼武者:梦之曙光",24)};}}
  var image=new Image{Source=img,Stretch=Stretch.Uniform,MaxHeight=height,VerticalAlignment=VerticalAlignment.Center};RenderOptions.SetBitmapScalingMode(image,BitmapScalingMode.HighQuality);AutomationProperties.SetName(image,"启动器图标");return image;}
 FrameworkElement PageTitle(string name,string detail){var title=Kai(name,narrow?30:36);var desc=Text(detail,13,true);desc.Margin=new Thickness(0,8,0,22);return Stack(title,desc);}
 FrameworkElement Section(string name,params FrameworkElement[] rows){var p=new StackPanel();var title=Kai(name,20);title.Margin=new Thickness(0,0,0,8);p.Children.Add(title);foreach(var row in rows)p.Children.Add(row);return new Border{Child=p,BorderBrush=Brush(Accent),BorderThickness=new Thickness(2,0,0,0),Background=Brush(Surface),CornerRadius=new CornerRadius(0,6,6,0),Padding=new Thickness(narrow?18:26,18,narrow?18:26,18),Margin=new Thickness(0,0,0,16)};}
 FrameworkElement Row(string label,FrameworkElement input,string desc=null){var title=Text(LongCopy?label+"（显示器与不同电脑兼容性说明）":label,14);FrameworkElement l=title;if(desc!=null){var d=Text(desc,12,true);d.Margin=new Thickness(0,4,0,0);l=Stack(title,d);}return new FieldRow(l,input);}
 ComboBox Combo(string id,string[] options,int selected,Action<int> setter,bool rebuild=false){var b=new ComboBox{ItemsSource=options,SelectedIndex=selected,FontSize=14*TextScale,MinHeight=42};b.ItemTemplate=WrappedTemplate();b.SelectionChanged+=delegate{if(b.SelectedIndex>=0){setter(b.SelectedIndex);Changed();if(rebuild)Dispatcher.BeginInvoke(new Action(()=>Rebuild(false)));}};AutomationProperties.SetName(b,id);Register(id,b);return b;}
 DataTemplate WrappedTemplate(){var t=new DataTemplate();var f=new FrameworkElementFactory(typeof(TextBlock));f.SetBinding(TextBlock.TextProperty,new Binding());f.SetValue(TextBlock.TextWrappingProperty,TextWrapping.Wrap);f.SetValue(TextBlock.FontSizeProperty,14*TextScale);f.SetValue(TextBlock.ForegroundProperty,Brush(Ink));t.VisualTree=f;return t;}
 CheckBox Switch(string id,bool value,Action<bool> setter){var c=new CheckBox{IsChecked=value,Content=Text(value?"开启":"关闭",14)};c.Click+=delegate{bool v=c.IsChecked==true;setter(v);((TextBlock)c.Content).Text=v?"开启":"关闭";Changed();};AutomationProperties.SetName(c,id);Register(id,c);return c;}
 FrameworkElement Slider(string id,double value,Action<double> setter){var g=Split(1,1);g.ColumnDefinitions[1].Width=new GridLength(66);var s=new Slider{Minimum=0,Maximum=100,Value=value,IsSnapToTickEnabled=true,TickFrequency=1};var v=Text(value.ToString("0.#")+"%",14);v.TextAlignment=TextAlignment.Right;v.VerticalAlignment=VerticalAlignment.Center;s.ValueChanged+=delegate{setter(s.Value);v.Text=s.Value.ToString("0.#")+"%";Changed();};Register(id,s);AutomationProperties.SetName(s,id);Put(g,s);Put(g,v,1);return g;}

 [StructLayout(LayoutKind.Sequential)]struct RECT{public int left,top,right,bottom;}
 [StructLayout(LayoutKind.Sequential)]struct MONITORINFO{public int size;public RECT monitor,work;public uint flags;}
 [DllImport("user32.dll")]static extern IntPtr MonitorFromWindow(IntPtr hwnd,uint flags);
 [DllImport("user32.dll")]static extern bool GetMonitorInfo(IntPtr monitor,ref MONITORINFO info);
 [DllImport("user32.dll")]static extern bool GetWindowRect(IntPtr hwnd,out RECT r);
 [DllImport("user32.dll")]static extern bool SetWindowPos(IntPtr hwnd,IntPtr after,int x,int y,int w,int h,uint flags);
 internal static Rect Fit(Rect wanted,Rect work){double w=Math.Min(wanted.Width,work.Width),h=Math.Min(wanted.Height,work.Height);return new Rect(Math.Max(work.Left,Math.Min(wanted.Left,work.Right-w)),Math.Max(work.Top,Math.Min(wanted.Top,work.Bottom-h)),w,h);}
 IntPtr WindowMessage(IntPtr hwnd,int msg,IntPtr wp,IntPtr lp,ref bool handled){if(msg==0x02E0||msg==0x007E||msg==0x001A)Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(ClampToMonitor));return IntPtr.Zero;}
 void ClampToMonitor(){if(Testing||WindowState!=WindowState.Normal)return;IntPtr h=new WindowInteropHelper(this).Handle;var info=new MONITORINFO{size=Marshal.SizeOf(typeof(MONITORINFO))};RECT wr;if(!GetMonitorInfo(MonitorFromWindow(h,2),ref info)||!GetWindowRect(h,out wr))return;var work=new Rect(info.work.left,info.work.top,info.work.right-info.work.left,info.work.bottom-info.work.top);var fit=Fit(new Rect(wr.left,wr.top,wr.right-wr.left,wr.bottom-wr.top),work);var source=PresentationSource.FromVisual(this);double sx=source==null?1:source.CompositionTarget.TransformToDevice.M11,sy=source==null?1:source.CompositionTarget.TransformToDevice.M22;MinWidth=Math.Min(360,work.Width/sx);MinHeight=Math.Min(300,work.Height/sy);if(Math.Abs(fit.X-wr.left)>.5||Math.Abs(fit.Y-wr.top)>.5||Math.Abs(fit.Width-(wr.right-wr.left))>.5||Math.Abs(fit.Height-(wr.bottom-wr.top))>.5)SetWindowPos(h,IntPtr.Zero,(int)fit.X,(int)fit.Y,(int)fit.Width,(int)fit.Height,0x14);}
 // Brings this window to the front (a second launcher asked for it).
 internal void Present(){if(WindowState==WindowState.Minimized)WindowState=WindowState.Normal;Show();Activate();Topmost=true;Topmost=false;Focus();}
}

internal static class RefinedProgram {
 [STAThread]static int Main(string[] args){try{
  AppContext.SetSwitch("Switch.System.Windows.DoNotScaleForDpiChanges",false);AppContext.SetSwitch("Switch.System.Windows.DoNotUsePresentationDpiCapabilityTier2OrGreater",false);
  string folder=System.IO.Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
  if(args.Length==1&&args[0]=="--version"){Console.WriteLine(DodLauncher.Version.Text);return 0;}
  // Test: the start-up Direct3D 11 check for the saved GPU and the game start it would lead to, written to <out>.
  if(args.Length==2&&args[0]=="--check-d3d11"){var ini=new DodLauncher.Ini(System.IO.Path.Combine(folder,"dod.ini"));string gpu=DodLauncher.GpuSettings.Read(ini),detail;bool ok=DodLauncher.GpuSettings.D3D11Works(folder,gpu,out detail);
   var m=new DodModel(folder,new DemoState());var s=m.GameStart(!ok);var env=s.EnvironmentVariables;
   File.WriteAllText(args[1],"d3d11="+(ok?"ok":"fail")+"\ndetail="+detail+"\ngpu="+(gpu.Length==0?"auto":gpu)+"\narguments="+s.Arguments+"\nDOD_CG_HD_DIR="+(env.ContainsKey("DOD_CG_HD_DIR")?env["DOD_CG_HD_DIR"]:"(unset)")+"\nDOD_GPU_AUTO_CAP="+env["DOD_GPU_AUTO_CAP"]+"\n",new System.Text.UTF8Encoding(false));return ok?0:3;}
  // Test: model-level checks on an isolated fixture folder (SelfTest.cs).
  if(args.Length==3&&args[0]=="--selftest")return SelfTest.Run(args[1],args[2]);
  // RecompLauncher: --prepare (its setup step) and --play (its Play button), without a window (Headless.cs).
  if(Headless.Handles(args))return Headless.Run(folder,args);
  var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
  // Test modes: an exception escaping to the dispatcher is written next to the results instead of a silent crash.
  if(args.Length>=2&&args[0].StartsWith("--")){string outDir=args[args.Length-1];app.DispatcherUnhandledException+=(s,e)=>{try{Directory.CreateDirectory(outDir);File.AppendAllText(System.IO.Path.Combine(outDir,"unhandled.txt"),e.Exception+"\n\n");}catch{}};}
  if(args.Length==3&&args[0]=="--verify-ui"){RenderOptions.ProcessRenderMode=RenderMode.SoftwareOnly;int code=ProductionChecks.Run(args[1],args[2]);app.Shutdown();return code;}
  if(args.Length==2&&args[0]=="--render"){RenderOptions.ProcessRenderMode=RenderMode.SoftwareOnly;int code=ProductionChecks.CaptureOnly(folder,args[1]);app.Shutdown();return code;}
  if(args.Length==1&&args[0]=="--software")RenderOptions.ProcessRenderMode=RenderMode.SoftwareOnly;
  // One launcher per game folder (the Fatal Frame II launcher's rule): a second start brings the first one to the front.
  string name="Local\\OnimushaDoD.Launcher."+((uint)folder.ToUpperInvariant().GetHashCode()).ToString("X8");bool created;
  using(var mutex=new Mutex(true,name,out created))using(var show=new EventWaitHandle(false,EventResetMode.AutoReset,name+".Show")){
   if(!created){show.Set();return 0;}
   var w=new RefinedWindow(folder);w.Closed+=delegate{app.Shutdown();};
   var waiter=new Thread(()=>{while(true){show.WaitOne();if(w.Dispatcher.HasShutdownStarted)return;w.Dispatcher.BeginInvoke(new Action(w.Present));}}){IsBackground=true};waiter.Start();
   app.Run(w);GC.KeepAlive(mutex);return 0;}
 }catch(Exception e){if(args.Length>=2){Directory.CreateDirectory(args[args.Length-1]);File.WriteAllText(System.IO.Path.Combine(args[args.Length-1],"failure.txt"),e.ToString());}else MessageBox.Show("启动器无法打开："+e.Message,"鬼武者:梦之曙光",MessageBoxButton.OK,MessageBoxImage.Error);return 1;}}
}
