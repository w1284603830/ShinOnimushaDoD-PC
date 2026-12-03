using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;
using DodLauncher;
using Forms=System.Windows.Forms;

// v0.4.0 (2026-11-24) launch flow, after the Ultraman launcher: one action that does the next thing for the current phase
// (put a disc in, start the game), errors on the page instead of message boxes where possible, the launcher minimised
// while the game runs and back with dod.ini read again when it exits (the in-game menu may have changed it); a game
// started outside the launcher is noticed too. Controller navigation after the Fatal Frame II launcher.
internal sealed partial class RefinedWindow {
 internal readonly LauncherPads Pads=new LauncherPads();
 Process game;bool externalGame;int lastExit=int.MinValue;
 DispatcherTimer flowTimer,padTimer;
 CancellationTokenSource importing;
 internal Phase Phase{get{return Model.PhaseFor(game!=null||externalGame);}}
 internal bool GameTracked{get{return game!=null;}}

 void StartFlow(){
  Pads.Open(); // tests list controllers too, but never navigate with them
  if(!Testing){padTimer=new DispatcherTimer(DispatcherPriority.Input){Interval=TimeSpan.FromMilliseconds(16)};padTimer.Tick+=PadTick;padTimer.Start();
   flowTimer=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(1500)};flowTimer.Tick+=delegate{WatchExternalGame();};flowTimer.Start();WatchExternalGame();}
  Rebuild(false);}
 void StopFlow(){if(padTimer!=null)padTimer.Stop();if(flowTimer!=null)flowTimer.Stop();Pads.Release();}

 // A game started outside the launcher (or by a previous launcher) counts as running too.
 void WatchExternalGame(){if(game!=null||Model.Busy)return;bool running;try{running=Game.Running(Model.Folder);}catch{return;}
  if(running==externalGame)return;externalGame=running;
  if(running){Pads.Release();SetNotice("游戏运行中 · 设置可在游戏内菜单调整");}else{ReloadAfterGame();SetNotice("游戏已退出 · 设置已重新读取");}
  Rebuild(false);}
 void ReloadAfterGame(){try{Model.Reload();HasHd=Model.HasHd;}catch(Exception e){SetNotice("重新读取设置失败："+e.Message);}Pads.Open();}

 internal string PrimaryLabel{get{switch(Phase){case Phase.Missing:return "缺少编译文件";case Phase.NeedDisc:return "放入光盘";case Phase.NeedBuild:return "准备游戏";case Phase.Running:return "游戏运行中";default:return "启动游戏";}}}
 void PrimaryAction(){switch(Phase){case Phase.NeedDisc:ChooseDisc();break;case Phase.NeedBuild:RunSetup();break;case Phase.Ready:StartGame();break;}}

 void ShowError(Exception e){SetNotice(DodModel.Friendly(e));if(!Testing)MessageBox.Show(this,DodModel.Friendly(e),"鬼武者:梦之曙光",MessageBoxButton.OK,MessageBoxImage.Warning);}
 void OnClosing(object sender,CancelEventArgs e){if(Model.Busy){e.Cancel=true;SetNotice("文件处理尚未完成，请稍候或点击取消。");return;}try{FlushSave();}catch{}}
 void Busy(bool value){Model.Busy=value;ConfigureMotion();if(Root!=null)Root.IsEnabled=!value;}

 // A disc image: merged DVD9, disc A or disc B, recognised by its boot program. The first one that can boot (merged or
 // A) also prepares the boot files the game starts from.
 internal async void ChooseDisc(){try{Model.RequireIdle();FlushSave();var d=new OpenFileDialog{Filter="ISO 镜像 (*.iso)|*.iso",Title="放入新鬼武者光盘镜像（PC 合盘、Disc A 或 Disc B）"};if(d.ShowDialog(this)!=true)return;await InsertDiscFile(d.FileName);}catch(Exception e){Busy(false);ShowError(e);}}
 internal async Task InsertDiscFile(string path){Busy(true);SetNotice("正在读取光盘…");string label;bool boot=false;
  DiscCheck check;
  try{label=await Task.Run(()=>Model.InsertDisc(path));check=await Task.Run(()=>Setup.Check(Model.Folder,path));}finally{Busy(false);}
  if(check!=null&&!check.Ok){Model.Reload();Rebuild(false);throw new InvalidDataException("这张光盘不能使用："+check.Error+"\n\n"+Setup.Requirement);}
  if(check!=null)Model.DiscEdition=check.Edition;
  Model.Save();
  if(!Model.BootReady&&(label=="PC 合盘"||label=="Disc A")){Busy(true);SetNotice("正在准备启动文件…");try{await Task.Run(()=>{var img=new DiscImage(path);img.ExtractBootFiles(Path.Combine(Model.Folder,"game","discA"));});boot=true;}finally{Busy(false);}}
  SetNotice("已放入"+label+(check!=null?"（"+check.Label+"）":"")+"："+Path.GetFileName(path)+(boot?" · 启动文件已准备":"")+(Model.State.DiscMode==1&&(!File.Exists(Model.Resolve(Model.DiscA))||!File.Exists(Model.Resolve(Model.DiscB)))?" · 还可放入另一张光盘":""));Rebuild(false);}

 async void StartGame(){try{Model.RequireIdle();FlushSave();
  Busy(true);SetNotice("正在检查游戏镜像…");LaunchPlan plan;
  try{plan=await Task.Run(()=>Model.PrepareLaunch());}finally{Busy(false);}
  if(plan.Missing!=null&&!Testing&&MessageBox.Show(this,"未放入 Disc "+plan.Missing+"，到换盘处会暂停。仍要启动吗？","光盘未齐",MessageBoxButton.YesNo,MessageBoxImage.Information)!=MessageBoxResult.Yes)return;
  // Start-up check: can this PC create a Direct3D 11 device on the GPU the game will use? If not, this run uses the
  // game's CPU raster with the HD textures and HD CG off (GpuSettings.D3D11Works, DodModel.GameStart).
  Busy(true);SetNotice("正在检查 Direct3D 11…");string gpuName=Model.SelectedGpu,folder=Model.Folder;Tuple<bool,string> d3d;
  try{d3d=await Task.Run(()=>{string detail;bool ok=GpuSettings.D3D11Works(folder,gpuName,out detail);return Tuple.Create(ok,detail);});}finally{Busy(false);}
  bool cpuRaster=!d3d.Item1;
  if(cpuRaster){string text="Direct3D 11 初始化失败（"+d3d.Item2+"）。\n\n将使用 CPU 光栅化运行游戏，并自动关闭高清纹理和高清 CG 功能。画面会比较粗糙，速度也可能较慢。\n\n更新显卡驱动，或在「画面与声音」改选显卡后，下次启动会重新检查。";
   SetNotice("Direct3D 11 初始化失败，本次使用 CPU 光栅化运行（高清纹理、高清 CG 已关闭）。");
   if(!Testing)MessageBox.Show(this,text,"鬼武者:梦之曙光",MessageBoxButton.OK,MessageBoxImage.Warning);}
  Busy(true);SetNotice("正在准备启动文件…");try{await Task.Run(()=>Model.PrepareBoot(plan));}finally{Busy(false);}
  Pads.Release(); // some controllers allow only one HID reader: the game's
  var started=Model.StartGame(cpuRaster);lastExit=int.MinValue;
  if(started!=null){game=started;game.EnableRaisingEvents=true;game.Exited+=delegate{Dispatcher.BeginInvoke(new Action(OnGameExited));};}
  SetNotice((plan.Merged?"游戏已启动 · 合盘模式，无需换盘":"游戏已启动 · 按剧情自动换盘")+(cpuRaster?" · CPU 光栅化（D3D11 初始化失败）":"")+" · 游戏内长按 Esc 或 1P 手柄 START 打开菜单");
  Rebuild(false);
  if(State.CloseAfterLaunch)Close();else if(!Testing)WindowState=WindowState.Minimized;
 }catch(Exception e){Busy(false);Pads.Open();ShowError(e);}}

 void OnGameExited(){if(game==null)return;int code=0;try{code=game.ExitCode;}catch{}game.Dispose();game=null;lastExit=code;
  ReloadAfterGame();if(!Testing)Present();
  SetNotice(code==0?"游戏已退出 · 设置已重新读取":"游戏异常退出（代码 0x"+code.ToString("X8")+"）· 日志在 logs\\last-run.log");Rebuild(false);}
 internal int LastExitCode{get{return lastExit;}}
 internal void OpenLogs(){string path=Path.Combine(Model.Folder,"logs");Directory.CreateDirectory(path);Process.Start(new ProcessStartInfo(path){UseShellExecute=true});}

 // ------------------------------------------------------------------ controller navigation
 int padLast;DateTime padRepeatAt;
 void PadTick(object sender,EventArgs e){if(!Pads.Available)return;int bits=Pads.Poll();
  if(!IsActive||game!=null||externalGame||Model.Busy||WindowState==WindowState.Minimized){padLast=bits;return;}
  int pressed=bits&~padLast;padLast=bits;const int dirs=LauncherPads.Up|LauncherPads.Down|LauncherPads.Left|LauncherPads.Right;
  if((bits&dirs)!=0){if((pressed&dirs)!=0)padRepeatAt=DateTime.UtcNow.AddMilliseconds(350);else if(DateTime.UtcNow>=padRepeatAt){pressed|=bits&dirs;padRepeatAt=DateTime.UtcNow.AddMilliseconds(110);}}
  if(pressed==0)return;
  if((pressed&LauncherPads.LB)!=0)PageStep(-1);else if((pressed&LauncherPads.RB)!=0)PageStep(1);
  else if((pressed&LauncherPads.Start)!=0){if(Phase==Phase.Ready||Phase==Phase.NeedDisc||Phase==Phase.NeedBuild)PrimaryAction();}
  else if((pressed&LauncherPads.B)!=0)PadBack();else if((pressed&LauncherPads.A)!=0)PadActivate();
  else if((pressed&LauncherPads.Up)!=0)PadMove(FocusNavigationDirection.Up);else if((pressed&LauncherPads.Down)!=0)PadMove(FocusNavigationDirection.Down);
  else if((pressed&LauncherPads.Left)!=0)PadMove(FocusNavigationDirection.Left);else if((pressed&LauncherPads.Right)!=0)PadMove(FocusNavigationDirection.Right);}
 internal void PageStep(int step){int at=Array.IndexOf(RailOrder,Page);int next=RailOrder[(at+step+RailOrder.Length)%RailOrder.Length];Select(next);Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(FocusFirst));}
 internal void FocusFirst(){var first=Controls.Where(c=>!c.Key.StartsWith("nav-")&&c.Value.IsVisible&&c.Value.IsEnabled&&c.Value.Focusable).Select(c=>c.Value).FirstOrDefault();if(first==null)first=Launch;if(first!=null){first.Focus();first.BringIntoView();}}
 internal void PadMove(FocusNavigationDirection dir){var el=Keyboard.FocusedElement as FrameworkElement;
  if(el==null||!Root.IsAncestorOf(el)){if(el is ComboBoxItem){el.MoveFocus(new TraversalRequest(dir));return;}FocusFirst();return;}
  var cb=el as ComboBox;if(cb!=null&&!cb.IsDropDownOpen&&(dir==FocusNavigationDirection.Left||dir==FocusNavigationDirection.Right)){int n=cb.SelectedIndex+(dir==FocusNavigationDirection.Right?1:-1);if(n>=0&&n<cb.Items.Count)cb.SelectedIndex=n;return;}
  var sl=el as System.Windows.Controls.Slider;if(sl!=null&&(dir==FocusNavigationDirection.Left||dir==FocusNavigationDirection.Right)){sl.Value=Math.Max(sl.Minimum,Math.Min(sl.Maximum,sl.Value+(dir==FocusNavigationDirection.Right?5:-5)));return;}
  el.MoveFocus(new TraversalRequest(dir));var now=Keyboard.FocusedElement as FrameworkElement;if(now!=null)now.BringIntoView();}
 internal void PadActivate(){object el=Keyboard.FocusedElement;
  var item=el as ComboBoxItem;if(item!=null){var owner=ItemsControl.ItemsControlFromItemContainer(item) as ComboBox;if(owner!=null){owner.SelectedItem=owner.ItemContainerGenerator.ItemFromContainer(item);owner.IsDropDownOpen=false;owner.Focus();}return;}
  var cb=el as ComboBox;if(cb!=null){cb.IsDropDownOpen=true;Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(delegate{var c=cb.ItemContainerGenerator.ContainerFromIndex(Math.Max(0,cb.SelectedIndex)) as ComboBoxItem;if(c!=null)c.Focus();}));return;}
  var ch=el as CheckBox;if(ch!=null){if(ch.IsEnabled){ch.IsChecked=ch.IsChecked!=true;ch.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));}return;}
  var tb=el as ToggleButton;if(tb!=null){if(tb.IsEnabled)tb.IsChecked=tb.IsChecked!=true;return;}
  var b=el as System.Windows.Controls.Button;if(b!=null&&b.IsEnabled)b.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));}
 internal void PadBack(){object el=Keyboard.FocusedElement;
  var item=el as ComboBoxItem;if(item!=null){var owner=ItemsControl.ItemsControlFromItemContainer(item) as ComboBox;if(owner!=null){owner.IsDropDownOpen=false;owner.Focus();}return;}
  var cb=el as ComboBox;if(cb!=null&&cb.IsDropDownOpen){cb.IsDropDownOpen=false;return;}
  Control nav;var fe=el as FrameworkElement;bool inContent=fe!=null&&ContentSurface!=null&&ContentSurface.IsAncestorOf(fe);
  if(Page!=PageHome&&inContent&&Controls.TryGetValue("nav-"+Page,out nav)){nav.Focus();return;}
  if(Page!=PageHome){Select(PageHome);Dispatcher.BeginInvoke(DispatcherPriority.Loaded,new Action(delegate{if(Launch!=null)Launch.Focus();}));return;}
  if(Launch!=null)Launch.Focus();}

 // ------------------------------------------------------------------ files: HD textures, memory card
 void ChooseTextures(){Model.RequireIdle();FlushSave();var d=new OpenFileDialog{Title="选择高清纹理 ZIP，可同时选择两盘的纹理包",Filter="ZIP 压缩包 (*.zip)|*.zip",Multiselect=true};if(d.ShowDialog(this)==true)RunImport(true,d.FileNames,true);}
 sealed class DialogOwner:Forms.IWin32Window{readonly IntPtr handle;internal DialogOwner(Window w){handle=new WindowInteropHelper(w).Handle;}public IntPtr Handle{get{return handle;}}}
 void ChooseSave(bool zip){Model.RequireIdle();FlushSave();string source=null;if(zip){var d=new OpenFileDialog{Title="选择分享的存档 ZIP",Filter="ZIP 压缩包 (*.zip)|*.zip"};if(d.ShowDialog(this)==true)source=d.FileName;}else using(var d=new Forms.FolderBrowserDialog{Description="选择 BISLPM-66275、mc0 或 savedata 存档文件夹",ShowNewFolderButton=false}){if(d.ShowDialog(new DialogOwner(this))==Forms.DialogResult.OK)source=d.SelectedPath;}
  if(source==null)return;if(MessageBox.Show(this,"将导入所选存档，并自动备份当前进度。继续吗？","导入存档",MessageBoxButton.OKCancel,MessageBoxImage.Information)==MessageBoxResult.OK)RunImport(false,new[]{source},zip);}
 async void RunImport(bool textures,string[] paths,bool zip){Window progressWindow=null;try{Model.RequireIdle();importing=new CancellationTokenSource();Busy(true);
  var text=Text("正在检查文件…",14);var bar=new ProgressBar{Minimum=0,Maximum=100,Height=6,Margin=new Thickness(0,18,0,18)};var cancel=Button("取消",()=>{importing.Cancel();SetNotice("正在取消，请稍候…");});cancel.HorizontalAlignment=HorizontalAlignment.Right;
  progressWindow=new Window{Title=textures?"安装高清纹理":"导入存档",Owner=this,Width=Math.Min(440,Math.Max(300,ActualWidth-30)),SizeToContent=SizeToContent.Height,WindowStartupLocation=WindowStartupLocation.CenterOwner,ResizeMode=ResizeMode.NoResize,ShowInTaskbar=false,Background=Brush(Field),Foreground=Brush(Ink),Content=new Border{Padding=new Thickness(24),Child=Stack(text,bar,cancel)}};
  progressWindow.Closing+=delegate(object s,CancelEventArgs e){if(Model.Busy){e.Cancel=true;importing.Cancel();text.Text="正在取消，请稍候…";}};progressWindow.Show();
  var updates=new Progress<ImportProgress>(v=>{text.Text=v.Message;bar.Value=v.Percent;});var token=importing.Token;
  ImportResult result=await Task.Run(()=>textures?ContentImport.InstallTextures(Model.Folder,paths,updates,token):ContentImport.ImportSave(Model.Folder,paths[0],zip,updates,token));
  if(textures){try{Model.CompleteTextures();HasHd=Model.HasHd;}catch(Exception e){SetNotice("纹理已安装，但启用设置保存失败。请手动打开高清纹理。");throw new IOException("纹理文件已安装；设置未保存。"+e.Message,e);}SetNotice("高清纹理已启用：新增 "+result.Installed+"，保留已有 "+result.Existing+"，汉化保护跳过 "+result.Protected+"。");}
  else SetNotice("存档已导入。"+(result.Backup==null?"":"原存档备份："+result.Backup));
 }catch(OperationCanceledException){SetNotice("已取消，原有数据未更改。");}catch(Exception e){ShowError(e);}finally{Busy(false);if(progressWindow!=null)progressWindow.Close();if(importing!=null){importing.Dispose();importing=null;}Rebuild(false);}}
 void OpenBackups(){Model.RequireIdle();string path=Path.Combine(ContentImport.SaveRoot(Model.Folder),"import-backups");if(!Directory.Exists(path)){SetNotice("尚未生成导入备份。");return;}Process.Start(new ProcessStartInfo(path){UseShellExecute=true});}
}
