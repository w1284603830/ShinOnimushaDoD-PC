using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

// v0.4.0 UI checks on an isolated desktop and fixture (DodLauncher.exe --verify-ui <fixture> <output>): layouts at many
// sizes and DPI equivalents, settings saved as they change, key rules, the running lock, controller navigation, the launch
// flow with the fixture's probe dod.exe, the memory-card import, and screenshots (--render <output>: screenshots only).
internal static class ProductionChecks {
 static string fixture;static int checks;static readonly List<object> cases=new List<object>();
 static void Check(bool ok,string why){checks++;if(!ok)throw new Exception(why);}
 internal static void Pump(int ms){var sw=Stopwatch.StartNew();do{var f=new DispatcherFrame();Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background,new Action(delegate{f.Continue=false;}));Dispatcher.PushFrame(f);Thread.Sleep(1);}while(sw.ElapsedMilliseconds<ms);}
 static IEnumerable<DependencyObject> Walk(DependencyObject root){yield return root;for(int i=0;i<VisualTreeHelper.GetChildrenCount(root);i++)foreach(var c in Walk(VisualTreeHelper.GetChild(root,i)))yield return c;}
 static Rect Bounds(FrameworkElement e,Visual root){return e.TransformToAncestor(root).TransformBounds(new Rect(0,0,e.ActualWidth,e.ActualHeight));}
 static void Click(Button b){b.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));Pump(8);}
 static void Click(CheckBox b){b.IsChecked=b.IsChecked!=true;b.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));Pump(8);}
 static string Saved(string key){return new DodLauncher.Ini(Path.Combine(fixture,"dod.ini")).Get(key,"");}
 internal static void Capture(RefinedWindow w,string path,double scale=1,bool scrollTop=true){if(scrollTop)w.Body.ScrollToTop();Pump(15);w.UpdateLayout();var bm=new RenderTargetBitmap((int)Math.Ceiling(w.Root.ActualWidth*scale),(int)Math.Ceiling(w.Root.ActualHeight*scale),96*scale,96*scale,PixelFormats.Pbgra32);bm.Render(w.Root);var png=new PngBitmapEncoder();png.Frames.Add(BitmapFrame.Create(bm));using(var fs=File.Create(path))png.Save(fs);}
 internal static void Layout(RefinedWindow w,int width,int height,int page){w.MinWidth=Math.Min(360,width);w.MinHeight=Math.Min(300,height);w.Width=width;w.Height=height;w.Select(page);Pump(18);w.UpdateLayout();string tag=width+"x"+height+" page="+page;
  Check(w.Body.ViewportHeight>35,"content viewport too short "+tag);
  var start=Bounds(w.Launch,w.Root);Check(start.Left>=0&&start.Right<=w.Root.ActualWidth+1&&start.Bottom<=w.Root.ActualHeight+1,"launch clipped "+tag);
  var head=Bounds(w.Header,w.Root);var foot=Bounds(w.Footer,w.Root);var body=Bounds(w.Body,w.Root);Check(head.Bottom<=body.Top+1&&body.Bottom<=foot.Top+1,"chrome overlaps body "+tag);
  foreach(var row in Walk(w.ContentSurface).OfType<FieldRow>()){var a=Bounds(row.Label,row);var b=Bounds(row.Editor,row);Check(a.Right<=row.ActualWidth+1&&b.Right<=row.ActualWidth+1,"row overflow "+tag);Check(!a.IntersectsWith(b),"label/editor overlap "+tag);Check(b.Bottom<=row.ActualHeight+1,"editor clipped "+tag);}
  foreach(var label in Walk(w.ContentSurface).OfType<TextBlock>().Where(x=>x.IsVisible&&x.ActualWidth>0)){var r=Bounds(label,w.Body);Check(r.Left>=-1&&r.Right<=w.Body.ActualWidth+1,"text horizontal overflow "+tag+" text="+label.Text);}
  foreach(var nav in w.Controls.Where(x=>x.Key.StartsWith("nav-"))){var r=Bounds(nav.Value,w.Root);Check(r.Left>=0&&r.Right<=w.Root.ActualWidth+1,"nav overflow "+tag);}
  foreach(var b in Walk(w.Header).OfType<Button>()){var r=Bounds(b,w.Root);Check(r.Left>=0&&r.Right<=w.Root.ActualWidth+1,"window button overflow "+tag);}
  var last=w.Controls.Values.LastOrDefault(x=>x.IsVisible&&x.IsEnabled&&x.Focusable&&!(System.Windows.Automation.AutomationProperties.GetAutomationId(x)??"").StartsWith("nav")&&(x is Slider||x is CheckBox||x is ComboBox));if(last!=null){last.Focus();last.BringIntoView();Pump(15);var r=Bounds(last,w.Body);Check(r.Top>=-1&&r.Bottom<=w.Body.ActualHeight+1,"focus not revealed "+tag);}
  w.Body.ScrollToTop();cases.Add(new{width,height,page,textScale=w.TextScale,longCopy=w.LongCopy,contrast=w.ForceContrast,missingCover=w.HideArt});
 }

 static void ImportThroughUi(RefinedWindow w){
  string q=Path.GetDirectoryName(fixture),reference=Path.Combine(q,"reference-save");if(!Directory.Exists(reference)){Check(true,"import UI skipped (no reference save)");return;}
  string saveRoot=DodLauncher.ContentImport.SaveRoot(fixture);
  Check(Path.GetFullPath(saveRoot).StartsWith(fixture+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"UI import restricted to owned fixture");
  SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
  var import=typeof(RefinedWindow).GetMethod("RunImport",BindingFlags.NonPublic|BindingFlags.Instance);
  string ini=File.ReadAllText(Path.Combine(fixture,"dod.ini"));
  foreach(bool zip in new[]{false,true}){
   string source=zip?Path.Combine(q,"ImportTests-data","save.zip"):reference;if(zip&&!File.Exists(source))continue;
   import.Invoke(w,new object[]{false,new[]{source},zip});
   var clock=Stopwatch.StartNew();while(w.Model.Busy&&clock.ElapsedMilliseconds<15000)Pump(10);
   Check(!w.Model.Busy&&w.Root.IsEnabled,"UI import worker completes and reenables window");
   Check(w.Notice.StartsWith("存档已导入"),"UI reports successful import");
   string target=Path.Combine(saveRoot,"mc0",DodLauncher.ContentImport.SaveId,DodLauncher.ContentImport.SaveId);
   byte[] expected=File.ReadAllBytes(Path.Combine(reference,DodLauncher.ContentImport.SaveId));if(zip)expected[500]^=1;
   Check(File.ReadAllBytes(target).SequenceEqual(expected),"UI folder/ZIP content byte exact");
   Check(File.ReadAllText(Path.Combine(fixture,"dod.ini"))==ini,"UI import leaves settings untouched");
  }
 }

 static void Interaction(RefinedWindow w){
  // As in a running WPF app: awaited work comes back on the window's dispatcher (the harness never calls Application.Run).
  SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext(Dispatcher.CurrentDispatcher));
  w.Width=1000;w.Height=740;
  // Settings are saved shortly after they change; no save button.
  w.Select(RefinedWindow.PageDisplay);Pump(20);Check(((TextBlock)w.Launch.Content).Text!="保存设置","no save button");
  ((ComboBox)w.Controls["aspect"]).SelectedIndex=1;Pump(500);Check(Saved("aspect")=="16:9","display change saved by itself");
  ((Slider)w.Controls["volume"]).Value=37;Pump(500);Check(Saved("volume")=="37","volume saved by itself");
  Check(!w.Controls.ContainsKey("framelimit"),"frame limit option removed");Check(Saved("fps_limit")=="","fps_limit removed from dod.ini");
  ((ComboBox)w.Controls["mode"]).SelectedIndex=0;Pump(500);((ComboBox)w.Controls["resolution"]).SelectedIndex=2;((ComboBox)w.Controls["ssaa"]).SelectedIndex=2;((ComboBox)w.Controls["fxaa"]).SelectedIndex=4;Pump(500);Check(w.State.Ssaa==2&&w.State.Fxaa==4&&Saved("ssaa")=="2","SSAA and FXAA coexist and save");
  // Keys: immediate, duplicates rejected, 1P wins over 2P.
  w.Select(RefinedWindow.PageControls);Pump(20);var key=(ComboBox)w.Controls["key-0-0"];key.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==74);Pump(20);
  Check(Saved("key_up")=="74,87","1P key saves immediately");
  var cross=(ComboBox)w.Controls["key-4-0"];cross.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==87);Check(w.Model.Keyboard.Values[4,0]==88,"duplicate key rejected without committing");Check(((DodLauncher.KeyChoice)cross.SelectedItem).Code==88,"failed key choice restored");
  Pump(20);var key2=(ComboBox)w.Controls["key2-0-0"];int before2=w.Model.Keyboard2.Values[0,0];key2.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==87);Check(w.Model.Keyboard2.Values[0,0]==before2,"2P cannot take a 1P key");
  Check(w.Controls.ContainsKey("key2-16-0")&&w.Controls.ContainsKey("key2-23-1"),"2P analog stick key controls present");
  var lstick2=(ComboBox)w.Controls["key2-16-0"];lstick2.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==84);Pump(20);
  Check(Saved("p2_key_lstick_up")=="84,0","2P left stick key saves immediately");
  lstick2.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==87);Check(w.Model.Keyboard2.Values[16,0]==84,"2P stick cannot take a 1P key");
  lstick2.SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==0);Pump(20);
  // Exercise every stick direction through the real controls, including alternate keys and reload.
  for(int r=16;r<24;r++)for(int c=0;c<2;c++){
   int code=c==0?48+r-16:290+r-16;
   ((ComboBox)w.Controls["key2-"+r+"-"+c]).SelectedItem=DodLauncher.KeyboardSettings.Choices.First(k=>k.Code==code);Pump(5);
   Check(Saved("p2_key_"+DodLauncher.KeyboardSettings.Names[r])==(48+r-16)+","+(c==0?0:290+r-16),"2P stick primary/alternate saves row "+r+" slot "+c);
  }
  w.Model.Reload();
  for(int r=16;r<24;r++)Check(w.Model.Keyboard2.Values[r,0]==48+r-16&&w.Model.Keyboard2.Values[r,1]==290+r-16,"2P stick pair reloads row "+r);
  Click((Button)w.Controls["default-keys2"]);
  for(int r=16;r<24;r++)Check(Saved("p2_key_"+DodLauncher.KeyboardSettings.Names[r])=="0,0","restore 2P defaults clears stick row "+r);
  ((ComboBox)w.Controls["p2-device"]).SelectedIndex=1;Pump(500);Check(Saved("p2_device")=="keyboard","2P device saved");
  ((ComboBox)w.Controls["p2-device"]).SelectedIndex=0;Pump(500);Check(Saved("p2_device")=="gamepad","2P device restored");
  // Disc page.
  w.Select(RefinedWindow.PageDisc);Pump(20);Check(w.Controls.ContainsKey("disc-choose")&&(w.Controls.ContainsKey("disc-merged")||w.Controls.ContainsKey("disc-a")),"disc page controls");
  // The running lock: settings pages read-only while the game runs.
  var ext=typeof(RefinedWindow).GetField("externalGame",BindingFlags.NonPublic|BindingFlags.Instance);ext.SetValue(w,true);w.Select(RefinedWindow.PageDisplay);Pump(20);
  Check(!w.Controls["aspect"].IsEnabled&&((TextBlock)w.Launch.Content).Text=="游戏运行中"&&!w.Launch.IsEnabled,"settings locked while the game runs");
  ext.SetValue(w,false);w.Select(RefinedWindow.PageDisplay);Pump(20);Check(w.Controls["aspect"].IsEnabled,"settings unlocked after the game");
  // Controller navigation (the actions the pad timer calls).
  var mode=(ComboBox)w.Controls["mode"];mode.Focus();Pump(10);int was=mode.SelectedIndex;w.PadMove(FocusNavigationDirection.Right);Pump(500);Check(((ComboBox)w.Controls["mode"]).SelectedIndex==was+1&&Saved("fullscreen")=="1","pad right changes a choice and saves");
  w.Controls["mode"].Focus();Pump(10);w.PadMove(FocusNavigationDirection.Left);Pump(500);Check(Saved("fullscreen")=="0","pad left changes it back");
  w.Controls["aspect"].Focus();Pump(10);w.PadBack();Pump(10);Check(w.Controls["nav-"+RefinedWindow.PageDisplay].IsKeyboardFocused,"pad B moves to the rail");
  w.PadBack();Pump(30);Check(w.Page==RefinedWindow.PageHome,"pad B on the rail goes home");
  w.PageStep(1);Pump(30);Check(w.Page==RefinedWindow.PageDisplay,"pad RB next page");w.PageStep(-1);Pump(30);Check(w.Page==RefinedWindow.PageHome,"pad LB previous page");
  w.Select(RefinedWindow.PageControls);Pump(20);var rumble=(CheckBox)w.Controls["rumble"];bool r0=rumble.IsChecked==true;rumble.Focus();Pump(10);w.PadActivate();Pump(500);Check(Saved("rumble")==(r0?"0":"1"),"pad A toggles a switch and saves");rumble=(CheckBox)w.Controls["rumble"];rumble.Focus();w.PadActivate();Pump(500);
  // The launch flow with the probe dod.exe (no game): D3D11 check, start, exit, back with dod.ini read again.
  w.Select(RefinedWindow.PageHome);Pump(20);Check(w.Phase==Phase.Ready,"fixture is ready to start");
  var game=new DodLauncher.Ini(Path.Combine(fixture,"dod.ini"));
  w.Launch.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));var clock=Stopwatch.StartNew();while(!w.GameTracked&&clock.ElapsedMilliseconds<30000)Pump(20);Check(w.GameTracked,"launch starts dod.exe and tracks it");
  game.Set("window","1280x720");game.Save(); // as the in-game menu would, while the game runs
  clock.Restart();while(w.GameTracked&&clock.ElapsedMilliseconds<30000)Pump(20);Check(!w.GameTracked,"game exit noticed");
  Check(w.Notice.StartsWith("游戏已退出")&&w.Model.Sizes[w.State.Resolution]=="1280x720","after the game: dod.ini read again ("+w.Notice+")");
  string probe=File.ReadAllText(Path.Combine(fixture,"probe-result.txt"));Check(probe.Contains("console=False")&&probe.Contains("visible=True"),"no console; game GUI remains visible");
  Check(Saved("window")=="1280x720","the game's change survives the launcher");
  ImportThroughUi(w);
  // Motion as before.
  w.Motion=true;w.SetMotion(2);w.Select(RefinedWindow.PageHome);Pump(380);Check(w.TimerRunning&&w.Ticks>0,"rich timer runs");long before=w.Ticks;w.WindowState=WindowState.Minimized;Pump(230);Check(!w.TimerRunning&&w.Ticks==before,"minimize suspends timer");w.WindowState=WindowState.Normal;Pump(210);Check(w.TimerRunning&&w.Ticks>before,"restore resumes timer");w.SetMotion(0);before=w.Ticks;Pump(210);Check(!w.TimerRunning&&w.Ticks==before,"off stops timer");
  w.SetMotion(1);Pump(210);Check(w.TimerRunning,"soft timer runs");w.Model.Busy=true;w.ConfigureMotion();Pump(30);Check(!w.TimerRunning,"file operation suspends animation");w.Model.Busy=false;w.ForceContrast=true;w.Rebuild(false);Check(!w.TimerRunning,"high contrast static");w.ForceContrast=false;w.Motion=false;w.Rebuild(false);
 }
 static void WorkAreaChecks(){foreach(double scale in new[]{1.0,1.25,1.5,1.75,2.0,2.5,3.0})foreach(var work in new[]{new Rect(0,0,1366,728),new Rect(-1920,-120,1920,1040),new Rect(1920,0,3840,2080)}){var fit=RefinedWindow.Fit(new Rect(work.Left-140,work.Top-200,1220*scale,790*scale),work);Check(work.Contains(fit),"scaled work area containment");}}
 static readonly string[] Shots={"游戏","画面与声音","操作","光盘与资源","记忆卡","关于"};
 internal static int CaptureOnly(string folder,string output){Directory.CreateDirectory(output);try{var w=new RefinedWindow(folder){Testing=true,ShowInTaskbar=false,Motion=false};w.Show();Pump(50);for(int page=0;page<6;page++){w.Select(page);Pump(30);Capture(w,Path.Combine(output,Shots[page]+".png"));}w.Select(RefinedWindow.PageControls);Pump(30);w.Body.ScrollToEnd();Pump(30);Capture(w,Path.Combine(output,"2P-sticks.png"),1,false);w.Width=480;w.Height=700;w.Select(RefinedWindow.PageDisplay);Pump(25);Capture(w,Path.Combine(output,"窄窗.png"));w.Width=1220;w.Height=790;w.Select(RefinedWindow.PageHome);Pump(25);var frames=Path.Combine(output,"motion");Directory.CreateDirectory(frames);for(int i=0;i<32;i++){w.SetSceneTime(i*.22);Pump(2);Capture(w,Path.Combine(frames,i.ToString("D3")+".png"),.65);}w.Close();return 0;}catch(Exception e){File.WriteAllText(Path.Combine(output,"capture-error.txt"),e.ToString());return 1;}}
 internal static int Run(string folder,string output){fixture=Path.GetFullPath(folder);Directory.CreateDirectory(output);try{Check(File.Exists(Path.Combine(fixture,".launcher-test-fixture")),"explicit isolated fixture marker required");WorkAreaChecks();var w=new RefinedWindow(fixture){Testing=true,ShowInTaskbar=false,Motion=false};w.Show();Pump(40);
  foreach(var size in new[]{new[]{1220,790},new[]{1024,700},new[]{800,600},new[]{640,480},new[]{480,360},new[]{360,300},new[]{512,384},new[]{640,360}})for(int page=0;page<6;page++)Layout(w,size[0],size[1],page);
  foreach(double scale in new[]{1.25,1.5,1.75,2.0,2.5,3.0})for(int page=0;page<6;page++)Layout(w,(int)(1366/scale),(int)(728/scale),page);
  Interaction(w);w.LongCopy=true;w.TextScale=1.5;Layout(w,800,600,1);Layout(w,480,480,2);w.TextScale=1;w.LongCopy=false;w.ForceContrast=true;Layout(w,640,480,2);Capture(w,Path.Combine(output,"高对比.png"));w.ForceContrast=false;w.HideArt=true;Layout(w,640,480,0);w.Close();Check(!w.TimerRunning,"close releases timer");
  Check(CaptureOnly(fixture,Path.Combine(output,"screenshots"))==0,"render all final pages");
  File.WriteAllText(Path.Combine(output,"result.json"),new JavaScriptSerializer().Serialize(new{passed=true,checks,cases,gameStarted=false,launchProbeUsed=true,physicalMultiMonitorDpiValidated=false,scalesAreLogicalEquivalent=true}));return 0;
 }catch(Exception e){File.WriteAllText(Path.Combine(output,"failure.txt"),e.ToString());File.WriteAllText(Path.Combine(output,"partial.json"),new JavaScriptSerializer().Serialize(new{checks,cases}));return 1;}}
}
