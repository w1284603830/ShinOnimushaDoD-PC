using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Threading;
using DodLauncher;

// RecompLauncher's setup step and game start (recomplauncher.json), without a window:
//   DodLauncher.exe --prepare --disc1=<image> [--disc2=<image>]
//     checks the discs, then generates, compiles and installs the game as 准备游戏 does (Setup.cs), printing
//     "progress <0 to 1> <text>" lines, and "wrong-input <disc1|disc2> <reason>" for a disc that can't be used. When the
//     installed game is this release's build (Setup.Built) of the same edition it prints "progress 1 Already built".
//   DodLauncher.exe --play --disc1=<image> [--disc2=<image>]
//     puts the discs into dod.ini as the window does when a disc is put in, and starts dod.exe as its start button
//     does (boot files, the Direct3D 11 check); returns dod.exe's exit code.
// Disc 1 is SLPM-66275 or the single-image PC disc (then Disc 2 is not used). Without these arguments the window opens
// as before.
internal static class Headless {
 // --play's own exit codes, before dod.exe starts (recomplauncher.json exit_codes); dod.exe itself returns 0, 1 or 2.
 internal const int NotBuilt = 0x0D0D0001, BadDisc = 0x0D0D0002, Running = 0x0D0D0003;
 const string Requirement = "Needs the Japanese release, VER 1.02 (Disc 1 SLPM-66275, Disc 2 SLPM-66276), or a Chinese edition built on it (two discs, or the single-image PC disc). The US and European releases are not supported.";
 static TextWriter Out;

 internal static bool Handles(string[] args) { return args.Length > 0 && (args[0] == "--prepare" || args[0] == "--play"); }

 internal static int Run(string folder, string[] args) {
  // RecompLauncher reads what the step prints as UTF-8 (a window program has no console of its own to set).
  Out = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
  string disc1 = null, disc2 = null;
  for (int i = 1; i < args.Length; i++) {
   if (args[i].StartsWith("--disc1=")) disc1 = args[i].Substring(8);
   else if (args[i].StartsWith("--disc2=")) disc2 = args[i].Substring(8);
   else { Out.WriteLine("unknown argument: " + args[i]); return 2; }
  }
  if (disc1 == "") disc1 = null;
  if (disc2 == "") disc2 = null;
  try { return args[0] == "--prepare" ? Prepare(folder, disc1, disc2) : Play(folder, disc1, disc2); }
  catch (Exception e) { Out.WriteLine(e); Out.WriteLine(e.Message); return 1; }
 }

 static void Progress(double fraction, string text) { Out.WriteLine("progress " + fraction.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture) + " " + text); }
 // A line of the build's own output. Its own "progress n/m" lines are turned into progress lines by the caller; a line
 // that would read as one of RecompLauncher's is left out.
 static void Echo(string line) {
  string t = line.TrimStart();
  if (t.StartsWith("progress ") || t.StartsWith("wrong-input ")) return;
  Out.WriteLine(line);
 }
 static int WrongInput(string id, string reason) { Out.WriteLine("wrong-input " + id + " " + reason); return 1; }
 static string EditionName(string edition) { return edition == "jp" ? "Japanese release" : edition == "zh" ? "Chinese edition built on the Japanese release" : edition; }

 // Why the image can't be used as Disc 1 (disc "A": SLPM-66275 or the single-image PC disc) or Disc 2 ("B"); null if it can.
 static string DiscProblem(string path, string disc, out DiscImage image) {
  image = null;
  if (!File.Exists(path)) return "The file isn't there any more: " + path;
  try { image = new DiscImage(path); } catch (Exception) { return "This isn't a PlayStation 2 disc image (.iso). " + Requirement; }
  if (image.Disc == null) return "This isn't Shin Onimusha: Dawn of Dreams (Japan). " + Requirement;
  if (disc == "A" && image.Disc == "B") return "This is Disc 2 (SLPM-66276). Pick Disc 1 (SLPM-66275) here, and this one as Disc 2.";
  if (disc == "B" && image.Merged) return "This is the single-image PC disc: pick it as Disc 1 and leave Disc 2 empty.";
  if (disc == "B" && image.Disc == "A") return "This is Disc 1 (SLPM-66275). Pick Disc 2 (SLPM-66276) here.";
  return null;
 }

 static int Prepare(string folder, string disc1, string disc2) {
  Progress(0, "Checking your discs");
  string src = Setup.SourceDir(folder), py = Setup.Python(folder);
  if (src == null || py == null) { Out.WriteLine("The source or python folder is missing next to DodLauncher.exe: download the game again."); return 1; }
  if (Game.Running(folder)) { Out.WriteLine("The game is running: quit it, then set it up again."); return 1; }
  DiscCheck check = null;
  if (disc1 != null) {
   DiscImage image, image2;
   string reason = DiscProblem(disc1, "A", out image);
   if (reason == null) { check = Setup.Check(folder, disc1); if (!check.Ok) reason = check.Error; }
   if (reason != null) return WrongInput("disc1", reason);
   if (image.Merged && disc2 != null) Out.WriteLine("Disc 1 is the single-image PC disc: Disc 2 is not used.");
   else if (disc2 != null) {
    reason = DiscProblem(disc2, "B", out image2);
    if (reason == null) { var check2 = Setup.Check(folder, disc2); if (!check2.Ok) reason = check2.Error; }
    if (reason != null) return WrongInput("disc2", reason);
   }
   else if (!image.Merged) Out.WriteLine("No Disc 2: the game will stop where it asks for it. Add Disc 2 on the game's page to play on.");
   Out.WriteLine("Disc 1: " + EditionName(check.Edition));
  }
  if (Setup.Built(folder, check == null ? null : check.Edition)) { Progress(1, "Already built"); return 0; }
  if (disc1 == null) { Out.WriteLine("Setting the game up needs Disc 1 (SLPM-66275)."); return 1; }
  if (Setup.VisualStudio() == null) {
   Out.WriteLine("Missing: Microsoft Visual Studio 2022 Build Tools with \"Desktop development with C++\" (the game is compiled on this PC).");
   Out.WriteLine("Install them from " + Setup.BuildToolsUrl + " (or open DodLauncher.exe, which offers to), then set the game up again.");
   return 1;
  }
  string id = Setup.BuildId(folder);
  Out.WriteLine("Build id " + (id.Length > 0 ? id.Substring(0, Math.Min(12, id.Length)) : "(none: not a release package)") + ", into " + folder);
  var token = CancellationToken.None; // RecompLauncher's Cancel ends the whole process tree
  Setup.ClearStamp(folder);
  Progress(0.02, "Generating the game's code from Disc 1 (2-5 minutes)");
  var lines = new List<string>();
  int code = Setup.Generate(folder, src, py, disc1, l => { lines.Add(l); Echo(l); }, token);
  var generated = Setup.Parse(lines, code);
  if (code != 0 || !generated.Ok) { Out.WriteLine("Generating the game's code failed (code " + code + ")" + (generated.Error.Length > 0 ? ": " + generated.Error : ".")); return 1; }
  Progress(0.25, "Compiling the game (20-60 minutes the first time)");
  code = Setup.BuildAll(src, "-Part game", l => { double f = Setup.CompileFraction(l); if (f < 0) Echo(l); else Progress(0.25 + 0.7 * f, "Compiling the game (20-60 minutes the first time)"); }, token);
  if (code != 0) { Out.WriteLine("Compiling the game failed (code " + code + "). The full log is source\\build\\game.log in the game's folder."); return 1; }
  Progress(0.96, "Installing the game");
  code = Setup.BuildAll(src, "-Part install -Dist " + Setup.Quote(folder), Echo, token);
  if (code != 0) { Out.WriteLine("Installing the game failed (code " + code + ")."); return 1; }
  Setup.WriteStamp(folder, generated.Edition);
  Progress(1, "Ready: " + EditionName(generated.Edition));
  return 0;
 }

 static int Play(string folder, string disc1, string disc2) {
  var model = new DodModel(folder, new DemoState());
  if (!model.HasGame) { Out.WriteLine("The game isn't built yet: set it up first."); return NotBuilt; }
  if (Game.Running(folder)) { Out.WriteLine("The game is already running."); return Running; }
  if (disc1 == null) { Out.WriteLine("No Disc 1 was given."); return BadDisc; }
  DiscImage image;
  string reason = DiscProblem(disc1, "A", out image);
  if (reason != null) { Out.WriteLine(reason); return BadDisc; }
  // The discs, kept the way the window keeps them (disc_mode with disc_merged, or disc_a and disc_b).
  var ini = new Ini(model.IniPath);
  if (image.Merged) { ini.Set("disc_mode", "merged"); ini.Set("disc_merged", PortablePaths.Store(folder, disc1)); }
  else { ini.Set("disc_mode", "dual"); ini.Set("disc_a", PortablePaths.Store(folder, disc1)); ini.Set("disc_b", disc2 == null ? "" : PortablePaths.Store(folder, disc2)); }
  ini.Save();
  if (!model.BootReady) image.ExtractBootFiles(Path.Combine(folder, "game", "discA"));
  string detail;
  bool cpuRaster = !GpuSettings.D3D11Works(folder, model.SelectedGpu, out detail);
  if (cpuRaster) Out.WriteLine("Direct3D 11 failed (" + detail + "): this run uses the CPU raster, without the HD textures and HD movies.");
  var start = model.GameStart(cpuRaster);
  // Big Picture mode is played from the couch: full screen there, whatever the window setting (not saved to dod.ini).
  if (Environment.GetEnvironmentVariable("RECOMPLAUNCHER_MODE") == "bigpicture") start.Arguments = (start.Arguments + " --fullscreen 1").Trim();
  using (var game = Process.Start(start)) { game.WaitForExit(); return game.ExitCode; }
 }
}
