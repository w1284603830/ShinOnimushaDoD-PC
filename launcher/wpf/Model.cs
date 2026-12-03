using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using DodLauncher;

internal sealed class LaunchPlan {
 internal DiscImage A,B;internal bool Merged;internal string Missing;
}

// What the home page's single action does next (v0.4.0, after the Ultraman launcher's phases). Public build: NeedBuild =
// a supported disc is in but this folder has no game yet (or it was built from the other edition): Setup.cs generates
// the code from the disc and compiles it.
internal enum Phase { Missing, NeedDisc, NeedBuild, Ready, Running }

// [v0.4.0, 2026-11-24] Settings model. Every change is saved at once (the window calls Save shortly after an edit). A save
// reads dod.ini again and writes only the keys whose launcher value changed since the last load or save, so values the
// game's in-game menu wrote meanwhile (window, fullscreen, fullscreen_mode, p1_device, p2_device, perf_overlay) survive,
// as do comments and keys the launcher does not know. Removed settings (fps_limit, vsync, gs_vsync, gs_scale, refresh,
// disc) are dropped from the file at every save.
internal sealed class DodModel {
 internal readonly string Folder;internal readonly DemoState State;
 internal readonly List<string> Sizes=new List<string>();internal List<GpuChoice> Gpus=new List<GpuChoice>();
 internal bool HasHd,Busy;internal int MotionLevel=2;internal string DiscA,DiscB,DiscMerged,Warning;
 // disc_edition (launcher key): jp / zh, from tools/prepare_game.py check when a disc was put in.
 internal string DiscEdition="";
 internal KeyboardSettings Keyboard;
 internal Player2Keys Keyboard2;internal string Warning2;
 // 1P keys win: a key 1P takes is cleared from 2P (SaveKeys sets this when it happened).
 internal bool Keys2Cleared;
 static readonly string[] Retired={"fps_limit","vsync","gs_vsync","gs_scale","refresh","disc","plugin_dante","plugin_samanosuke_kuga","plugin_oni3_issen"};
 Ini projection; // the launcher's own values applied to the file as last loaded / saved
 internal string IniPath{get{return Path.Combine(Folder,"dod.ini");}}
 internal DodModel(string folder,DemoState state){Folder=Path.GetFullPath(folder);State=state;Reload();}

 internal void Reload(){var ini=new Ini(IniPath);Keyboard=KeyboardSettings.Load(ini,out Warning);Keyboard2=Player2Keys.Load(ini,Keyboard,out Warning2);
  string p1=ini.Get("p1_device","auto"),p2=ini.Get("p2_device","gamepad");State.P1Device=p1=="gamepad"?1:p1=="keyboard"?2:0;State.P2Device=p2=="keyboard"?1:p2=="off"?2:0;State.InGameMenu=ini.Get("ingame_menu","1")!="0";
  DiscEdition=ini.Get("disc_edition","");
  DiscA=ini.Get("disc_a","");DiscB=ini.Get("disc_b","");DiscMerged=ini.Get("disc_merged","");
  if(DiscA.Length==0)DiscA=Guess("discA*.iso");if(DiscB.Length==0)DiscB=Guess("discB*.iso");if(DiscMerged.Length==0)DiscMerged=Guess("*DVD9*.iso");
  string mode=ini.Get("disc_mode","");if(mode.Length==0)mode=DiscA.Length==0&&DiscB.Length==0&&DiscMerged.Length>0?"merged":"dual";State.DiscMode=mode=="merged"?0:1;
  State.Mode=ini.Get("fullscreen","0")=="1"?(ini.Get("fullscreen_mode","")=="borderless"?1:2):0;State.Aspect=ini.Get("aspect","4:3")=="16:9"?1:0;State.Rumble=ini.Get("rumble","1")!="0";State.Volume=AudioSettings.Read(ini);
  State.HD=TextureSettings.Get(ini.Get("gs_options",""),"texture_dir").Length>0;HasHd=ContentImport.HasTextures(Folder);
  State.Fxaa=Math.Max(0,Array.IndexOf(FxaaSettings.Levels,FxaaSettings.Read(ini.Get("gs_options",""))));State.Ssaa=SsaaSettings.Read(ini);
  string gpu=GpuSettings.Read(ini);Gpus=GpuSettings.Choices(Folder,gpu);State.Gpu=Math.Max(0,Gpus.FindIndex(c=>c.Name==gpu));
  State.RenderProfile=Math.Max(0,Math.Min(3,ini.GetInt("render_profile",0)));
  MotionLevel=Math.Max(0,Math.Min(2,ini.GetInt("launcher_motion",2)));State.CloseAfterLaunch=ini.Get("launcher_close_after_launch","0")=="1";
  Sizes.Clear();Sizes.AddRange(new[]{"640x480","800x600","1024x768","1280x720","1280x960","1600x900","1920x1080","1920x1440","2560x1440","3840x2160"});
  Size saved;string raw=ini.Get("window","1280x960");if(!DisplaySettings.TrySize(raw,out saved))saved=new Size(1280,960);string selected=saved.Width+"x"+saved.Height;if(!Sizes.Contains(selected))Sizes.Add(selected);
  Sizes.Sort((a,b)=>{Size x,y;DisplaySettings.TrySize(a,out x);DisplaySettings.TrySize(b,out y);int c=x.Width.CompareTo(y.Width);return c==0?x.Height.CompareTo(y.Height):c;});State.Resolution=Sizes.IndexOf(selected);
  projection=ini.Clone();Write(projection);
 }

 // The launcher's settings written into ini (the projection and each save use the same rules).
 void Write(Ini ini){
  ini.Set("disc_edition",DiscEdition??"");
  ini.Set("render_profile",State.RenderProfile.ToString(System.Globalization.CultureInfo.InvariantCulture));
  ini.Set("disc_mode",State.DiscMode==0?"merged":"dual");ini.Set("disc_a",PortablePaths.Store(Folder,(DiscA??"").Trim()));ini.Set("disc_b",PortablePaths.Store(Folder,(DiscB??"").Trim()));ini.Set("disc_merged",PortablePaths.Store(Folder,(DiscMerged??"").Trim()));
  ini.Set("fullscreen",State.Mode!=0?"1":"0");ini.Set("fullscreen_mode",State.Mode==1?"borderless":"exclusive");ini.Set("window",Sizes[Math.Max(0,Math.Min(Sizes.Count-1,State.Resolution))]);ini.Set("aspect",State.Aspect==1?"16:9":"4:3");
  ini.Set("rumble",State.Rumble?"1":"0");ini.Set("volume",((int)Math.Round(State.Volume)).ToString(System.Globalization.CultureInfo.InvariantCulture));
  ini.Set("p1_device",State.P1Device==1?"gamepad":State.P1Device==2?"keyboard":"auto");ini.Set("p2_device",State.P2Device==1?"keyboard":State.P2Device==2?"off":"gamepad");ini.Set("ingame_menu",State.InGameMenu?"1":"0");
  if(HasHd)TextureSettings.Write(ini,State.HD,Folder);FxaaSettings.Write(ini,FxaaSettings.Levels[Math.Max(0,Math.Min(FxaaSettings.Levels.Length-1,State.Fxaa))]);SsaaSettings.Write(ini,State.Ssaa);
  if(Gpus.Count>0)GpuSettings.Write(ini,Gpus[Math.Max(0,Math.Min(Gpus.Count-1,State.Gpu))].Name);
  ini.Set("launcher_motion",MotionLevel.ToString());ini.Set("launcher_close_after_launch",State.CloseAfterLaunch?"1":"0");
 }

 // Writes what changed since the last load or save (see the class comment). Returns the keys written or removed.
 internal List<string> Save(){RequireIdle();var next=projection.Clone();Write(next);var fresh=new Ini(IniPath);var changed=new List<string>();
  foreach(string key in next.Keys().Union(projection.Keys())){string was=projection.Get(key,null),now=next.Get(key,null);if(was==now)continue;if(now==null)fresh.Remove(key);else fresh.Set(key,now);changed.Add(key);}
  foreach(string key in Retired)if(fresh.Get(key,null)!=null){fresh.Remove(key);changed.Add(key);}
  if(changed.Count>0){RequireClosed();fresh.Save();}projection=next;return changed;}

 string Guess(string pattern){string dir=Folder;for(int up=0;up<4&&dir!=null;up++,dir=Path.GetDirectoryName(dir))try{foreach(string f in Directory.GetFiles(dir,pattern))return f;}catch{}return "";}
 internal string Resolve(string path){return String.IsNullOrWhiteSpace(path)?"":Path.GetFullPath(Path.IsPathRooted(path)?path:Path.Combine(Folder,path));}
 bool Exists(string path){string full=Resolve(path);return full.Length>0&&File.Exists(full);}
 internal bool HasGame{get{return File.Exists(Path.Combine(Folder,"dod.exe"));}}
 internal bool HasDisc{get{return State.DiscMode==0?Exists(DiscMerged):Exists(DiscA)||Exists(DiscB);}}
 // The edition the game in this folder was generated for (source\...\runner\generated.json), "" when unknown.
 internal string BuiltEdition{get{try{string f=Setup.GeneratedStamp(Folder);if(!File.Exists(f))return "";var m=System.Text.RegularExpressions.Regex.Match(File.ReadAllText(f),@"""edition""\s*:\s*""(\w+)""");return m.Success?m.Groups[1].Value:"";}catch{return "";}}}
 internal bool EditionMismatch{get{string b=BuiltEdition;return HasGame&&DiscEdition.Length>0&&b.Length>0&&b!=DiscEdition;}}
 internal Phase PhaseFor(bool running){return running?Phase.Running:!HasDisc?Phase.NeedDisc:!HasGame||EditionMismatch?(Setup.Available(Folder)?Phase.NeedBuild:Phase.Missing):Phase.Ready;}
 internal void RequireClosed(){if(Game.Running(Folder))throw new InvalidOperationException("游戏正在运行，请先退出游戏再修改设置、导入或再次启动。");}
 internal void RequireIdle(){if(Busy)throw new InvalidOperationException("正在处理文件，请稍候。");RequireClosed();}

 // Summaries for the home page.
 internal string DiscSummary{get{
  if(State.DiscMode==0)return Exists(DiscMerged)?"PC 合盘 · "+Path.GetFileName(Resolve(DiscMerged)):"PC 合盘 · 未放入";
  return "双盘 · Disc A "+(Exists(DiscA)?Path.GetFileName(Resolve(DiscA)):"未放入")+" · Disc B "+(Exists(DiscB)?Path.GetFileName(Resolve(DiscB)):"未放入");}}
 // The disc as two lines for the home page: the kind, and the image file name(s).
 internal string DiscTitle{get{return State.DiscMode==0?(Exists(DiscMerged)?"PC 合盘":"PC 合盘，未放入"):"双盘 "+(Exists(DiscA)?"A":"")+(Exists(DiscA)&&Exists(DiscB)?" + ":"")+(Exists(DiscB)?"B":"")+(!Exists(DiscA)&&!Exists(DiscB)?"未放入":"");}}
 internal string DiscFiles{get{if(State.DiscMode==0)return Exists(DiscMerged)?Path.GetFileName(Resolve(DiscMerged)):"";var names=new List<string>();if(Exists(DiscA))names.Add(Path.GetFileName(Resolve(DiscA)));if(Exists(DiscB))names.Add(Path.GetFileName(Resolve(DiscB)));return string.Join("、",names);}}
 internal string DisplaySummary{get{string size=Sizes[Math.Max(0,Math.Min(Sizes.Count-1,State.Resolution))].Replace("x"," × ");
  return (State.Mode==0?"窗口 "+size:State.Mode==1?"无边框全屏":"独占全屏")+"，"+(State.Aspect==1?"16:9":"4:3")+"，音量 "+(int)Math.Round(State.Volume)+"%";}}
 internal string PlayersSummary{get{return "1P "+new[]{"自动","手柄","键盘"}[State.P1Device]+"，2P "+new[]{"第二个手柄","键盘","不使用"}[State.P2Device];}}
 internal string Summary{get{return State.DiscMode==0?"PC 合盘 · 自动读取所选镜像":"双盘模式 · 按剧情自动换盘";}}

 // A disc image the player chose: merged DVD9, disc A or disc B, recognised by its boot program. Returns its label.
 internal string InsertDisc(string path){var img=new DiscImage(path);string label;
  if(img.Merged){State.DiscMode=0;DiscMerged=path;label="PC 合盘";}
  else if(img.Disc=="A"){State.DiscMode=1;DiscA=path;label="Disc A";}
  else if(img.Disc=="B"){State.DiscMode=1;DiscB=path;label="Disc B";}
  else throw new InvalidDataException("所选镜像不是新鬼武者光盘。\n\n"+Setup.Requirement);
  return label;}

 // 1P keys: saved at once; a key 1P takes is removed from 2P.
 internal void SaveKeys(KeyboardSettings draft){RequireIdle();string conflict=draft.Conflict();if(conflict!=null)throw new InvalidOperationException(conflict);var ini=new Ini(IniPath);draft.Write(ini);var p2=Keyboard2.Copy();Keys2Cleared=p2.ClearTaken(draft);if(Keys2Cleared)p2.Write(ini);RequireClosed();ini.Save();Keyboard=draft.Copy();Keyboard2=p2;Warning=null;}
 internal void SaveKeys2(Player2Keys draft){RequireIdle();string conflict=draft.Conflict(Keyboard);if(conflict!=null)throw new InvalidOperationException(conflict);var ini=new Ini(IniPath);draft.Write(ini);RequireClosed();ini.Save();Keyboard2=draft.Copy();Warning2=null;}
 internal void CompleteTextures(){RequireClosed();var ini=new Ini(IniPath);TextureSettings.Write(ini,true,Folder);ini.Save();HasHd=ContentImport.HasTextures(Folder);State.HD=true;if(HasHd)TextureSettings.Write(projection,true,Folder);}

 internal DiscImage ReadDisc(string path,string expected,bool merged){string full=Resolve(path);if(full.Length==0||!File.Exists(full))return null;var img=new DiscImage(full);
  if(merged){if(!img.Merged)throw new InvalidDataException("所选镜像不是新鬼武者 DVD9 合盘，请选择合盘或切换为双盘模式。");}
  else if(img.Merged||img.Disc!=expected)throw new InvalidDataException("Disc "+expected+" 选择错误，请检查镜像。" );return img;}
 internal LaunchPlan PrepareLaunch(){
  RequireClosed();
  if(!HasGame)throw new FileNotFoundException("还没有生成游戏程序：请先点击「准备游戏」。");
  var plan=new LaunchPlan{Merged=State.DiscMode==0};
  if(plan.Merged){plan.A=ReadDisc(DiscMerged,"A",true);if(plan.A==null)throw new FileNotFoundException("找不到合盘镜像，请放入光盘。");}
  else{plan.A=ReadDisc(DiscA,"A",false);plan.B=ReadDisc(DiscB,"B",false);if(plan.A==null&&plan.B==null)throw new FileNotFoundException("请放入至少一张新鬼武者光盘镜像。");if(plan.A==null||plan.B==null)plan.Missing=plan.A==null?"A":"B";}
  if(plan.A==null&&!File.Exists(Path.Combine(Folder,"game","discA","SLPM_662.75")))throw new FileNotFoundException("首次启动需要 Disc A 来准备启动文件。");return plan;
 }
 internal bool BootReady{get{return File.Exists(Path.Combine(Folder,"game","discA","SLPM_662.75"));}}
 internal void PrepareBoot(LaunchPlan plan){RequireClosed();string boot=Path.Combine(Folder,"game","discA");if(!File.Exists(Path.Combine(boot,"SLPM_662.75"))){if(plan.A==null)throw new InvalidOperationException("需要 Disc A 准备启动文件。");plan.A.ExtractBootFiles(boot);}}
 internal string SelectedGpu{get{return Gpus.Count==0?"":Gpus[Math.Max(0,Math.Min(Gpus.Count-1,State.Gpu))].Name;}}
 // cpuRaster (the start-up D3D11 check failed): this run only, dod.exe's own CPU raster ("--renderer cpu" over dod.ini)
 // instead of pcsx2gs.dll; HD textures, widescreen and the HD CG need the PCSX2 GS (DOD_CG_HD_DIR=0). dod.ini unchanged.
 internal ProcessStartInfo GameStart(bool cpuRaster){
  var start=new ProcessStartInfo(Path.Combine(Folder,"dod.exe")){WorkingDirectory=Folder,UseShellExecute=false,CreateNoWindow=true};
  var gpu=Gpus.Count==0?null:Gpus[Math.Max(0,Math.Min(Gpus.Count-1,State.Gpu))];
  start.EnvironmentVariables["DOD_GPU_AUTO_CAP"]=(gpu==null?0:gpu.RecommendedScaleCap).ToString(System.Globalization.CultureInfo.InvariantCulture);
  if(cpuRaster){start.Arguments="--renderer cpu";start.EnvironmentVariables["DOD_CG_HD_DIR"]="0";}
  return start;
 }
 internal Process StartGame(bool cpuRaster=false){RequireClosed();return Process.Start(GameStart(cpuRaster));}
 internal static string Friendly(Exception e){return e is UnauthorizedAccessException?"无法写入文件，请将游戏完整解压到有写入权限的文件夹。\n\n"+e.Message:e.Message;}
}
