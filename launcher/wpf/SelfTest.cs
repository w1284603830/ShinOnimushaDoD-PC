using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Web.Script.Serialization;
using DodLauncher;

// v0.4.0 model-level self-test (no window): DodLauncher.exe --selftest <fixture folder> <output folder>. The fixture must
// carry the .launcher-test-fixture marker; its dod.ini, dod.exe and test files are rewritten. Writes result.json.
// DOD_SELFTEST_ISO=<image> (optional, only read): a real disc image for the disc recognition check.
internal static class SelfTest {
 static readonly List<string> checks=new List<string>();
 static void Check(bool ok,string what){if(!ok)throw new Exception("FAILED: "+what);checks.Add(what);}
 static void Rejects(Action a,string what){bool rejected=false;try{a();}catch(InvalidOperationException){rejected=true;}catch(InvalidDataException){rejected=true;}catch(IOException){rejected=true;}Check(rejected,what);}
 static string Ini(string folder,string key){return new Ini(Path.Combine(folder,"dod.ini")).Get(key,null);}
 internal static int Run(string fixture,string output){Directory.CreateDirectory(output);try{
  fixture=Path.GetFullPath(fixture);Check(File.Exists(Path.Combine(fixture,".launcher-test-fixture")),"isolated fixture marker");
  string ini=Path.Combine(fixture,"dod.ini"),exe=Path.Combine(fixture,"dod.exe"),disc=Path.Combine(fixture,"test-merged.iso");
  foreach(var f in new[]{exe,disc})if(File.Exists(f))File.Delete(f);
  File.WriteAllText(ini,"# player's comment\ncustom_key = keep\nfps_limit = 0\nvsync = timer\ngs_scale = 3\nwindow = 1600x900\nfullscreen = 0\nvolume = 63\nkey_rstick_up = 73\nperf_overlay = 1\ndisc_mode = merged\ndisc_merged = test-merged.iso\n",new UTF8Encoding(false));
  var state=new DemoState();var m=new DodModel(fixture,state);
  Check(state.Volume==63&&m.Sizes[state.Resolution]=="1600x900","settings loaded");
  Check(m.Keyboard2.Values[0,0]==0,"2P default key I left out: 1P's stick key uses it");
  Check(m.PhaseFor(false)==Phase.NeedDisc,"no disc and no dod.exe: phase NeedDisc");
  File.WriteAllText(exe,"probe only");Check(m.PhaseFor(false)==Phase.NeedDisc,"no disc: phase NeedDisc");
  File.WriteAllText(disc,"not an image");Check(m.PhaseFor(false)==Phase.Ready&&m.PhaseFor(true)==Phase.Running,"disc present: Ready; running: Running");
  // Public build: with a source folder, no dod.exe = NeedBuild; a disc of another edition than the built game = NeedBuild.
  string srcDir=Path.Combine(fixture,"source"),stampDir=Path.Combine(srcDir,"third_party","src","PS2Recomp","ps2xRuntime","src","runner");
  Directory.CreateDirectory(Path.Combine(srcDir,"tools"));File.WriteAllText(Path.Combine(srcDir,"tools","prepare_game.py"),"");
  File.Delete(exe);Check(m.PhaseFor(false)==Phase.NeedBuild,"source present, no dod.exe: NeedBuild");
  File.WriteAllText(exe,"probe only");Directory.CreateDirectory(stampDir);File.WriteAllText(Path.Combine(stampDir,"generated.json"),"{\"edition\": \"jp\"}");
  m.DiscEdition="zh";Check(m.PhaseFor(false)==Phase.NeedBuild&&m.EditionMismatch,"built for jp, Chinese disc: NeedBuild");
  m.DiscEdition="jp";Check(m.PhaseFor(false)==Phase.Ready&&!m.EditionMismatch,"built for jp, Japanese disc: Ready");
  m.DiscEdition="";Directory.Delete(srcDir,true);Check(m.PhaseFor(false)==Phase.Ready,"no source folder, game present: Ready");
  var changed=m.Save();
  Check(Ini(fixture,"fps_limit")==null&&Ini(fixture,"vsync")==null&&Ini(fixture,"gs_scale")==null,"retired fps_limit / vsync / gs_scale removed");
  Check(Ini(fixture,"custom_key")=="keep"&&Ini(fixture,"perf_overlay")=="1"&&File.ReadAllText(ini).StartsWith("# player's comment"),"unknown keys and comments kept");
  Check(Ini(fixture,"window")=="1600x900"&&Ini(fixture,"volume")=="63","unchanged settings not rewritten");
  // The in-game menu writes while the launcher is open (as dod.exe's ps2_host_report::saveSetting does).
  var game=new Ini(ini);game.Set("window","1280x720");game.Set("p2_device","keyboard");game.Set("fullscreen","1");game.Set("fullscreen_mode","borderless");game.Save();
  state.Volume=40;changed=m.Save();
  Check(Ini(fixture,"volume")=="40","launcher change saved");
  Check(Ini(fixture,"window")=="1280x720"&&Ini(fixture,"p2_device")=="keyboard"&&Ini(fixture,"fullscreen")=="1"&&Ini(fixture,"fullscreen_mode")=="borderless","in-game menu values survive a launcher save");
  Check(changed.SequenceEqual(new[]{"volume"}),"only the changed key written ("+string.Join(",",changed)+")");
  m.Reload();Check(state.P2Device==1&&state.Mode==1&&m.Sizes[state.Resolution]=="1280x720","reload picks up the in-game menu values");
  state.P1Device=2;state.P2Device=2;state.InGameMenu=false;m.Save();
  Check(Ini(fixture,"p1_device")=="keyboard"&&Ini(fixture,"p2_device")=="off"&&Ini(fixture,"ingame_menu")=="0","devices and in-game menu saved");
  state.P1Device=0;state.P2Device=0;state.InGameMenu=true;m.Save();
  Check(Ini(fixture,"p1_device")=="auto"&&Ini(fixture,"p2_device")=="gamepad"&&Ini(fixture,"ingame_menu")=="1","devices restored");
  // Keys: 1P wins over 2P; 2P cannot take a 1P key.
  var keys=m.Keyboard.Copy();keys.Values[4,0]=78; // cross = N, 2P's default cross
  m.SaveKeys(keys);Check(m.Keys2Cleared&&m.Keyboard2.Values[4,0]==0&&Ini(fixture,"p2_key_cross")=="0,0","1P taking N clears it from 2P");
  var keys2=m.Keyboard2.Copy();keys2.Values[0,0]=87; // W: 1P's up
  Rejects(()=>m.SaveKeys2(keys2),"2P cannot take 1P's W");
  keys2=m.Keyboard2.Copy();keys2.Values[9,0]=0;keys2.Values[0,0]=79;m.SaveKeys2(keys2);Check(Ini(fixture,"p2_key_up")=="79,0","2P key saved (O moved from R1 to up)");
  keys2=m.Keyboard2.Copy();keys2.Values[1,0]=79;Rejects(()=>m.SaveKeys2(keys2),"2P duplicate rejected");
  // 2P analog stick keys: save, reload, conflict checks, and 1P priority.
  keys2=m.Keyboard2.Copy();keys2.Values[16,0]=84;keys2.Values[23,0]=71;m.SaveKeys2(keys2);
  Check(Ini(fixture,"p2_key_lstick_up")=="84,0"&&Ini(fixture,"p2_key_rstick_right")=="71,0","2P analog stick keys saved");
  m.Reload();Check(m.Keyboard2.Values[16,0]==84&&m.Keyboard2.Values[23,0]==71,"2P analog stick keys reloaded");
  keys2=m.Keyboard2.Copy();keys2.Values[17,0]=87;Rejects(()=>m.SaveKeys2(keys2),"2P stick cannot take 1P's W");
  keys2=m.Keyboard2.Copy();keys2.Values[17,0]=75;Rejects(()=>m.SaveKeys2(keys2),"2P stick cannot duplicate 2P's K");
  keys=m.Keyboard.Copy();keys.Values[14,0]=84;m.SaveKeys(keys);
  Check(m.Keys2Cleared&&m.Keyboard2.Values[16,0]==0&&Ini(fixture,"p2_key_lstick_up")=="0,0","1P taking T clears it from 2P's left stick");
  // Disc recognition.
  Rejects(()=>m.InsertDisc(disc),"a file that is not an image is refused");
  string iso=Environment.GetEnvironmentVariable("DOD_SELFTEST_ISO");string isoLabel=null;
  if(!string.IsNullOrEmpty(iso)&&File.Exists(iso)){var before=new Ini(ini).Get("disc_merged","");isoLabel=m.InsertDisc(iso);Check(isoLabel=="PC 合盘"||isoLabel=="Disc A"||isoLabel=="Disc B","real image recognised as "+isoLabel);m.Save();Check(m.HasDisc,"recognised image counts as inserted");}
  File.Delete(exe);File.Delete(disc);
  File.WriteAllText(Path.Combine(output,"result.json"),new JavaScriptSerializer().Serialize(new{passed=true,count=checks.Count,checks,iso=isoLabel}),Encoding.UTF8);return 0;
 }catch(Exception e){File.WriteAllText(Path.Combine(output,"failure.txt"),e.ToString());File.WriteAllText(Path.Combine(output,"result.json"),new JavaScriptSerializer().Serialize(new{passed=false,count=checks.Count,checks,error=e.Message}),Encoding.UTF8);return 1;}}
}
