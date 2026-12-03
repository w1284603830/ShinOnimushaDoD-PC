using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using DodLauncher;

// Public build: the game is not distributed. "准备游戏" makes it on the player's PC from the player's own disc:
//   1. Microsoft's C++ Build Tools (Visual Studio 2022): found with vswhere; when missing, the official installer
//      (aka.ms/vs/17/release/vs_BuildTools.exe) is downloaded and started with the C++ workload preselected
//   2. source\tools\prepare_game.py generate <disc>: checks the disc against recomp\discs.json, generates the code
//      from the disc's program and copies the boot files into game\discA
//   3. source\build_all.ps1 -Part game, then -Part install into this folder (dod.exe, pcsx2gs.dll, DLLs)
// The source folder is <launcher>\source (release package) or the launcher's parent (dist\ inside a clone).
// DodLauncher.exe --prepare runs steps 2 and 3 without a window (Headless.cs: RecompLauncher's setup step).
internal sealed class DiscCheck { internal bool Ok; internal string Edition = "", Label = "", Error = ""; }

internal static class Setup {
 internal const string Requirement = "需要日版《新鬼武者 DAWN OF DREAMS》：Disc 1 SLPM-66275 + Disc 2 SLPM-66276（VER 1.02），或以日版为底的中文版（双盘或 PC 合盘）。不支持美版、欧版。";
 internal const string BuildToolsUrl = "https://aka.ms/vs/17/release/vs_BuildTools.exe";
 internal static string EditionLabel(string edition) { return edition == "jp" ? "日版，主程序与 Redump 一致" : edition == "zh" ? "以日版为底的中文版" : edition; }

 internal static string SourceDir(string folder) {
  string inside = Path.Combine(folder, "source");
  if (File.Exists(Path.Combine(inside, "tools", "prepare_game.py"))) return inside;
  string parent = Path.GetDirectoryName(Path.GetFullPath(folder).TrimEnd('\\'));
  if (parent != null && File.Exists(Path.Combine(parent, "tools", "prepare_game.py"))) return parent;
  return null;
 }
 internal static bool Available(string folder) { return SourceDir(folder) != null; }
 internal static string GeneratedStamp(string folder) {
  string src = SourceDir(folder);
  return src == null ? "" : Path.Combine(src, "third_party", "src", "PS2Recomp", "ps2xRuntime", "src", "runner", "generated.json");
 }
 // The bundled embeddable Python (release package), else one on PATH.
 internal static string Python(string folder) {
  foreach (string p in new[] { Path.Combine(folder, "python", "python.exe"), Path.Combine(folder, "source", "python", "python.exe") })
   if (File.Exists(p)) return p;
  foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(';')) {
   try { string p = Path.Combine(dir.Trim(), "python.exe"); if (dir.Trim().Length > 0 && File.Exists(p) && new FileInfo(p).Length > 0) return p; } catch { }
  }
  return null;
 }

 // tools\prepare_game.py check: null when this folder has no source / Python (then only the boot program name is checked).
 internal static DiscCheck Check(string folder, string disc) {
  string src = SourceDir(folder), py = Python(folder);
  if (src == null || py == null) return null;
  var lines = new List<string>();
  int code = Run(py, "-I " + Quote(Path.Combine(src, "tools", "prepare_game.py")) + " check " + Quote(disc), src, Encoding.UTF8, lines.Add, CancellationToken.None);
  return Parse(lines, code);
 }
 internal static DiscCheck Parse(List<string> lines, int code) {
  string result = lines.LastOrDefault(l => l.StartsWith("RESULT ", StringComparison.Ordinal));
  if (result == null) return new DiscCheck { Ok = false, Error = "检查程序没有结果（代码 " + code + "）：" + string.Join(" / ", lines.Skip(Math.Max(0, lines.Count - 3))) };
  var d = (Dictionary<string, object>)new JavaScriptSerializer().DeserializeObject(result.Substring(7));
  var c = new DiscCheck { Ok = d.ContainsKey("ok") && true.Equals(d["ok"]) };
  if (d.ContainsKey("edition")) { c.Edition = (string)d["edition"]; c.Label = EditionLabel(c.Edition); }
  if (d.ContainsKey("error")) c.Error = (string)d["error"];
  return c;
 }

 // Visual Studio 2022 or its Build Tools with the C++ x64 compiler (CMake comes with the C++ workload).
 internal static string VisualStudio() {
  string vswhere = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Microsoft Visual Studio", "Installer", "vswhere.exe");
  if (!File.Exists(vswhere)) return null;
  var lines = new List<string>();
  Run(vswhere, "-products * -version [17.0,18.0) -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath", null, Encoding.UTF8, lines.Add, CancellationToken.None);
  foreach (string l in lines) {
   string path = l.Trim();
   if (path.Length > 0 && Directory.Exists(path) && File.Exists(Path.Combine(path, @"Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"))) return path;
  }
  return null;
 }

 internal static string Quote(string s) { return "\"" + s.Replace("\"", "\\\"") + "\""; }

 // Runs a console program without a window; each output line goes to onLine. Cancelling kills its whole process tree.
 internal static int Run(string exe, string args, string dir, Encoding encoding, Action<string> onLine, CancellationToken token, IDictionary<string, string> env = null) {
  var start = new ProcessStartInfo(exe, args) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true, StandardOutputEncoding = encoding, StandardErrorEncoding = encoding };
  if (dir != null) start.WorkingDirectory = dir;
  start.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
  if (env != null) foreach (var kv in env) start.EnvironmentVariables[kv.Key] = kv.Value;
  using (var p = new Process { StartInfo = start }) {
   p.OutputDataReceived += (s, e) => { if (e.Data != null) onLine(e.Data); };
   p.ErrorDataReceived += (s, e) => { if (e.Data != null) onLine(e.Data); };
   p.Start(); p.BeginOutputReadLine(); p.BeginErrorReadLine();
   using (token.Register(() => KillTree(p.Id))) p.WaitForExit();
   p.WaitForExit(); // drains the asynchronous readers
   token.ThrowIfCancellationRequested();
   return p.ExitCode;
  }
 }
 static void KillTree(int pid) {
  try { using (var k = Process.Start(new ProcessStartInfo("taskkill", "/PID " + pid + " /T /F") { UseShellExecute = false, CreateNoWindow = true })) k.WaitForExit(15000); } catch { }
 }

 // The build's steps, for the window (RunSetup) and DodLauncher.exe --prepare (Headless.cs).
 internal static int Generate(string folder, string src, string py, string disc, Action<string> onLine, CancellationToken token) {
  string args = "-I " + Quote(Path.Combine(src, "tools", "prepare_game.py")) + " generate " + Quote(disc) + " --boot-files " + Quote(Path.Combine(folder, "game", "discA"));
  return Run(py, args, src, Encoding.UTF8, onLine, token);
 }
 // build_all.ps1 with part ("-Part game", "-Part install -Dist <folder>"); PowerShell prints in the OEM code page.
 internal static int BuildAll(string src, string part, Action<string> onLine, CancellationToken token) {
  string ps = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe");
  var oem = Encoding.GetEncoding(CultureInfo.CurrentCulture.TextInfo.OEMCodePage);
  return Run(ps, "-NoProfile -ExecutionPolicy Bypass -File " + Quote(Path.Combine(src, "build_all.ps1")) + " " + part, src, oem, onLine, token);
 }
 // How far -Part game is, 0 to 1, from its "progress done/total" lines (Ninja) or, with the Visual Studio generator,
 // "compiled N files" every 50 files (about 1,900 in all); -1 for any other line.
 internal static double CompileFraction(string line) {
  var n = System.Text.RegularExpressions.Regex.Match(line, @"progress (\d+)/(\d+)");
  if (n.Success) return Math.Min(1.0, double.Parse(n.Groups[1].Value) / Math.Max(1.0, double.Parse(n.Groups[2].Value)));
  var m = System.Text.RegularExpressions.Regex.Match(line, @"compiled (\d+) files");
  return m.Success ? Math.Min(1.0, int.Parse(m.Groups[1].Value) / 1950.0) : -1;
 }

 // The build id: source\build-id.txt, which tools\make_release.ps1 writes from the files the game is built from, so a
 // release that changes only the launcher or the docs has the same one. "" without it (a clone): never counts as built.
 internal static string BuildId(string folder) {
  string src = SourceDir(folder);
  if (src == null) return "";
  try { return File.ReadAllText(Path.Combine(src, "build-id.txt")).Trim(); } catch (IOException) { return ""; }
 }
 // dod-build.json next to dod.exe: the build id and the edition of the installed game. Removed before a build starts and
 // written once it is installed, so a build cut short never counts; --prepare builds nothing while it matches.
 internal static string StampPath(string folder) { return Path.Combine(folder, "dod-build.json"); }
 internal static void ClearStamp(string folder) { File.Delete(StampPath(folder)); }
 internal static void WriteStamp(string folder, string edition) {
  var stamp = new Dictionary<string, object> { { "build", BuildId(folder) }, { "edition", edition } };
  File.WriteAllText(StampPath(folder), new JavaScriptSerializer().Serialize(stamp), new UTF8Encoding(false));
 }
 // edition null: any edition.
 internal static bool Built(string folder, string edition) {
  string id = BuildId(folder);
  if (id.Length == 0 || !File.Exists(Path.Combine(folder, "dod.exe")) || !File.Exists(StampPath(folder))) return false;
  try {
   var stamp = (Dictionary<string, object>)new JavaScriptSerializer().DeserializeObject(File.ReadAllText(StampPath(folder)));
   return id.Equals(stamp["build"]) && (edition == null || edition.Equals(stamp["edition"]));
  } catch (Exception) { return false; }
 }
}

internal sealed partial class RefinedWindow {
 CancellationTokenSource setupCancel;

 // The disc the code is generated from: the PC disc, or disc A (disc B carries the same program, but the game boots
 // from disc A's files).
 string SetupDisc() {
  if (State.DiscMode == 0) { string m = Model.Resolve(Model.DiscMerged); if (File.Exists(m)) return m; }
  else { string a = Model.Resolve(Model.DiscA); if (File.Exists(a)) return a; }
  return null;
 }

 internal async void RunSetup() {
  Window progressWindow = null;
  try {
   Model.RequireIdle(); FlushSave();
   string src = Setup.SourceDir(Model.Folder);
   if (src == null) throw new FileNotFoundException("找不到 source 文件夹。请完整解压下载的启动器压缩包，不要只取出 DodLauncher.exe。");
   string disc = SetupDisc();
   if (disc == null) throw new FileNotFoundException("准备游戏需要 PC 合盘或 Disc 1（SLPM-66275）。请先在「光盘与资源」放入。");
   string py = Setup.Python(Model.Folder);
   if (py == null) throw new FileNotFoundException("找不到 Python：请完整解压启动器压缩包（包含 python 文件夹）。");
   Busy(true); SetNotice("正在检查 Microsoft C++ 生成工具…");
   string vs;
   try { vs = await Task.Run(() => Setup.VisualStudio()); } finally { Busy(false); }
   if (vs == null) { await OfferBuildTools(); return; }

   setupCancel = new CancellationTokenSource(); var token = setupCancel.Token; Busy(true);
   var text = Text("正在准备…", 14); var bar = new ProgressBar { Minimum = 0, Maximum = 100, Height = 6, Margin = new Thickness(0, 14, 0, 12) };
   var log = new TextBox { IsReadOnly = true, Height = 220, FontFamily = new FontFamily("Consolas, Microsoft YaHei UI"), FontSize = 11.5, Background = Brush(Field), Foreground = Brush(Muted), BorderBrush = Brush(Edge), TextWrapping = TextWrapping.NoWrap, HorizontalScrollBarVisibility = ScrollBarVisibility.Auto, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
   var cancel = Button("取消", () => { setupCancel.Cancel(); text.Text = "正在取消，请稍候…"; }); cancel.HorizontalAlignment = HorizontalAlignment.Right; cancel.Margin = new Thickness(0, 12, 0, 0);
   var note = Text("首次编译约 20–60 分钟，取决于电脑性能。期间可以最小化启动器；取消后下次会从头开始。", 12, true); note.Margin = new Thickness(0, 0, 0, 10);
   progressWindow = new Window { Title = "准备游戏", Owner = this, Width = Math.Min(720, Math.Max(360, ActualWidth - 40)), SizeToContent = SizeToContent.Height, WindowStartupLocation = WindowStartupLocation.CenterOwner, ResizeMode = ResizeMode.CanMinimize, ShowInTaskbar = true, Background = Brush(Field), Foreground = Brush(Ink), Content = new Border { Padding = new Thickness(24), Child = Stack(note, text, bar, log, cancel) } };
   progressWindow.Closing += delegate(object s, CancelEventArgs e) { if (Model.Busy) { e.Cancel = true; setupCancel.Cancel(); text.Text = "正在取消，请稍候…"; } };
   progressWindow.Show();
   var tail = new Queue<string>();
   Action<string, double> report = (line, percent) => Dispatcher.BeginInvoke(new Action(() => {
    if (line != null) { tail.Enqueue(line); while (tail.Count > 300) tail.Dequeue(); log.Text = string.Join("\n", tail); log.ScrollToEnd(); }
    if (percent >= 0) bar.Value = percent;
   }));
   Action<string> stage = s => Dispatcher.BeginInvoke(new Action(() => { text.Text = s; SetNotice(s); }));
   string folder = Model.Folder;
   string failure = await Task.Run(() => {
    Setup.ClearStamp(folder);
    // 1. code from the disc (0-25 %)
    stage("1/3 检查光盘并生成游戏代码（约 2–5 分钟）…");
    var lines = new List<string>();
    int code = Setup.Generate(folder, src, py, disc, l => {
     lines.Add(l); double p = -1;
     if (l.StartsWith("STEP 2/4")) p = 3; else if (l.StartsWith("STEP 3/4")) p = 5; else if (l.StartsWith("STEP 4/4")) p = 22;
     report(l, p);
    }, token);
    var check = Setup.Parse(lines, code);
    if (code != 0 || !check.Ok) return "生成游戏代码失败：" + (check.Error.Length > 0 ? check.Error + "\n\n" + Setup.Requirement : "代码 " + code);
    Dispatcher.Invoke(new Action(() => { Model.DiscEdition = check.Edition; }));
    // 2. compile (25-95 %)
    stage("2/3 编译游戏（首次约 20–60 分钟）…");
    code = Setup.BuildAll(src, "-Part game", l => { double f = Setup.CompileFraction(l); report(l, f < 0 ? -1 : 25 + 70 * f); }, token);
    if (code != 0) return "编译失败（代码 " + code + "）。完整记录在 source\\build\\game.log。";
    // 3. install into this folder
    stage("3/3 安装到游戏文件夹…");
    code = Setup.BuildAll(src, "-Part install -Dist " + Setup.Quote(folder), l => report(l, 97), token);
    if (code != 0) return "安装失败（代码 " + code + "）。";
    Setup.WriteStamp(folder, check.Edition);
    report("完成", 100);
    return null;
   });
   if (failure != null) throw new InvalidOperationException(failure);
   Model.Save();
   SetNotice("游戏已准备好（" + Setup.EditionLabel(Model.DiscEdition) + "）。点击「启动游戏」开始。");
  } catch (OperationCanceledException) { SetNotice("已取消准备游戏。"); }
  catch (Exception e) { ShowError(e); }
  finally {
   Busy(false);
   if (progressWindow != null) progressWindow.Close();
   if (setupCancel != null) { setupCancel.Dispose(); setupCancel = null; }
   Rebuild(false);
  }
 }

 // No C++ Build Tools: download Microsoft's own installer and start it with the C++ workload chosen; then continue.
 async Task OfferBuildTools() {
  string msg = "编译游戏需要 Microsoft Visual Studio 2022 生成工具（C++）。\n\n点击「确定」将从微软官网下载官方安装程序并打开，已自动勾选「使用 C++ 的桌面开发」（约 3–6 GB，需要管理员权限）。\n\n安装完成后，启动器会继续准备游戏。";
  if (Testing || MessageBox.Show(this, msg, "需要 C++ 生成工具", MessageBoxButton.OKCancel, MessageBoxImage.Information) != MessageBoxResult.OK) { SetNotice("需要 Microsoft C++ 生成工具才能准备游戏。"); return; }
  string file = Path.Combine(Path.GetTempPath(), "vs_BuildTools.exe");
  Busy(true);
  try {
   SetNotice("正在从微软官网下载安装程序…");
   using (var web = new WebClient()) {
    ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
    await web.DownloadFileTaskAsync(new Uri(Setup.BuildToolsUrl), file);
   }
   SetNotice("微软安装程序已打开，请按提示完成安装…");
   // --wait: the bootstrapper returns when the installation has finished (0 ok, 3010 ok but a restart is pending).
   int code = await Task.Run(() => {
    using (var p = Process.Start(new ProcessStartInfo(file, "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --passive --norestart --wait") { UseShellExecute = true })) { p.WaitForExit(); return p.ExitCode; }
   });
   Busy(false);
   if (code != 0 && code != 3010) { SetNotice("C++ 生成工具没有安装完成（代码 " + code + "）。可以稍后再点「准备游戏」。"); return; }
   if (await Task.Run(() => Setup.VisualStudio()) == null) { SetNotice("没有检测到 C++ 生成工具。如果安装程序要求重启，请重启后再点「准备游戏」。"); return; }
   RunSetup();
  } catch (Win32Exception) { SetNotice("已取消安装 C++ 生成工具。"); }
  finally { Busy(false); }
 }

 // The game's object files (source\build\game, several GB) and the generated ELF copy: not needed to play.
 void CleanBuildCache() {
  Model.RequireIdle();
  string src = Setup.SourceDir(Model.Folder); if (src == null) { SetNotice("没有编译缓存。"); return; }
  string game = Path.Combine(src, "build", "game"), gen = Path.Combine(src, "build", "generate");
  if (!Directory.Exists(game) && !Directory.Exists(gen)) { SetNotice("没有编译缓存。"); return; }
  if (!Testing && MessageBox.Show(this, "删除编译缓存（source\\build\\game）？\n\n游戏本身不受影响；之后如需重新准备游戏，编译会从头开始。", "删除编译缓存", MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
  foreach (string d in new[] { game, gen }) if (Directory.Exists(d)) Directory.Delete(d, true);
  SetNotice("编译缓存已删除。");
 }
}
