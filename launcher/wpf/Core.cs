// Onimusha: Dawn of Dreams PC launcher: disc images, display settings, keyboard bindings, launch.
// Styled after the launchers of the Genma Onimusha and Onimusha 3 ports. Reads and writes dod.ini next to dod.exe
// (flat "key = value" lines, the format the host's main.cpp reads); keys the launcher does not know are kept as they are.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace DodLauncher
{
    internal static class Version { internal const string Text = "0.4.0"; }

    internal static class PortablePaths
    {
        internal static string Store(string folder, string value)
        {
            if (String.IsNullOrWhiteSpace(value)) return "";
            try {
                string root = Path.GetFullPath(folder).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;
                string full = Path.GetFullPath(Path.IsPathRooted(value) ? value : Path.Combine(root, value));
                return full.StartsWith(root, StringComparison.OrdinalIgnoreCase) ? full.Substring(root.Length) : value;
            } catch { return value; }
        }
    }

    internal static class UiFont
    {
        internal static FontFamily Family
        {
            get
            {
                foreach (FontFamily f in FontFamily.Families)
                    if (f.Name == "Microsoft YaHei" || f.Name == "微软雅黑") return f;
                return SystemFonts.MessageBoxFont.FontFamily;
            }
        }
    }

    // dod.ini: ordered "key = value" lines; comments and unknown keys survive a save.
    internal sealed class Ini
    {
        private readonly List<string> lines = new List<string>();
        internal readonly string Path;
        internal Ini(string path)
        {
            Path = path;
            if (File.Exists(path)) lines.AddRange(File.ReadAllLines(path, Encoding.UTF8));
        }
        private static bool Split(string line, out string key, out string value)
        {
            key = value = null;
            string t = line.Trim();
            if (t.Length == 0 || t[0] == '#' || t[0] == ';') return false;
            int eq = t.IndexOf('=');
            if (eq <= 0) return false;
            key = t.Substring(0, eq).Trim();
            value = t.Substring(eq + 1).Trim();
            return true;
        }
        internal string Get(string key, string fallback)
        {
            string result = fallback;
            foreach (string l in lines) { string k, v; if (Split(l, out k, out v) && k == key) result = v; }
            return result; // The runtime also uses the last occurrence.
        }
        internal int GetInt(string key, int fallback) { int v; return Int32.TryParse(Get(key, ""), out v) ? v : fallback; }
        internal void Set(string key, string value)
        {
            bool found = false;
            for (int i = 0; i < lines.Count; i++) { string k, v; if (Split(lines[i], out k, out v) && k == key) { lines[i] = key + " = " + value; found = true; } }
            if (!found) lines.Add(key + " = " + value);
        }
        internal void Remove(string key)
        {
            for (int i = lines.Count - 1; i >= 0; i--) { string k, v; if (Split(lines[i], out k, out v) && k == key) lines.RemoveAt(i); }
        }
        // [2026-11-24] For the launcher's change-only saves (DodModel.Save): a copy in memory, and the keys in file order.
        private Ini(string path, List<string> copy) { Path = path; lines.AddRange(copy); }
        internal Ini Clone() { return new Ini(Path, lines); }
        internal List<string> Keys()
        {
            var keys = new List<string>();
            foreach (string l in lines) { string k, v; if (Split(l, out k, out v) && !keys.Contains(k)) keys.Add(k); }
            return keys;
        }
        internal void Save()
        {
            if (lines.Count == 0 || !lines[0].StartsWith("#")) lines.Insert(0, "# 新鬼武者 PC settings (written by the launcher; command-line flags override them)");
            string temp = Path + ".tmp";
            File.WriteAllLines(temp, lines.ToArray(), new UTF8Encoding(false));
            if (File.Exists(Path)) File.Replace(temp, Path, null); else File.Move(temp, Path);
        }
    }

    internal static class AudioSettings
    {
        internal static int Read(Ini ini) { return Math.Max(0, Math.Min(100, ini.GetInt("volume", 100))); }
    }

    internal static class TextureSettings
    {
        internal static string PackFolder(string folder) { return Path.Combine(folder, "textures", "DoD_HD_CN"); }
        internal static string Get(string options, string key)
        {
            string value = "";
            foreach (string item in options.Split(';'))
            {
                int eq = item.IndexOf('=');
                if (eq >= 0 && item.Substring(0, eq).Trim() == key) value = item.Substring(eq + 1).Trim();
            }
            return value;
        }
        internal static void Write(Ini ini, bool enabled, string folder)
        {
            var keep = new List<string>();
            foreach (string item in ini.Get("gs_options", "").Split(';'))
            {
                if (item.Trim().Length == 0) continue;
                int eq = item.IndexOf('=');
                string key = eq >= 0 ? item.Substring(0, eq).Trim() : item.Trim();
                if (key != "texture_dir" && key != "texture_precache") keep.Add(item);
            }
            keep.Add("texture_dir=" + (enabled ? PortablePaths.Store(folder, PackFolder(folder)) : ""));
            keep.Add("texture_precache=0"); // Stream on demand; do not preload both discs into RAM.
            ini.Set("gs_options", String.Join(";", keep.ToArray()));
        }
    }

    internal static class FxaaSettings
    {
        internal static readonly int[] Levels = { 0, 2, 4, 8, 16 };
        internal static int Read(string options)
        {
            int enabled, quality;
            if (!Int32.TryParse(TextureSettings.Get(options, "fxaa"), out enabled) || enabled == 0) return 0;
            if (!Int32.TryParse(TextureSettings.Get(options, "fxaa_quality"), out quality) || Array.IndexOf(Levels, quality) < 1) return 4;
            return quality;
        }
        internal static void Write(Ini ini, int quality)
        {
            if (Array.IndexOf(Levels, quality) < 0) throw new ArgumentOutOfRangeException("quality");
            var keep = new List<string>();
            foreach (string item in ini.Get("gs_options", "").Split(';'))
            {
                if (item.Trim().Length == 0) continue;
                int eq = item.IndexOf('=');
                string key = eq >= 0 ? item.Substring(0, eq).Trim() : item.Trim();
                if (key != "fxaa" && key != "fxaa_quality") keep.Add(item);
            }
            keep.Add("fxaa=" + (quality == 0 ? "0" : "1"));
            keep.Add("fxaa_quality=" + (quality == 0 ? 4 : quality));
            ini.Set("gs_options", String.Join(";", keep.ToArray()));
        }
    }

    // Supersampling (dod.ini ssaa): the game renders the 3D picture this much taller than the window shows and filters
    // it down; it works with FXAA. It replaced the experimental MSAA, whose leftover gs_options msaa is removed on save.
    internal static class SsaaSettings
    {
        internal static readonly string[] Levels = { "1", "1.5", "2" };
        internal static int Read(Ini ini)
        {
            int index = Array.IndexOf(Levels, ini.Get("ssaa", "1").Trim());
            return index < 0 ? 0 : index;
        }
        internal static void Write(Ini ini, int index)
        {
            if (index < 0 || index >= Levels.Length) throw new ArgumentOutOfRangeException("index");
            ini.Set("ssaa", Levels[index]);
            var keep = new List<string>();
            foreach (string item in ini.Get("gs_options", "").Split(';')) {
                if (item.Trim().Length == 0) continue;
                int eq = item.IndexOf('=');
                string key = eq >= 0 ? item.Substring(0, eq).Trim() : item.Trim();
                if (key != "msaa") keep.Add(item);
            }
            ini.Set("gs_options", String.Join(";", keep.ToArray()));
        }
        internal static double Factor(int index) { return index == 2 ? 2.0 : index == 1 ? 1.5 : 1.0; }
    }

    internal sealed class GpuChoice
    {
        internal readonly string Name;  // gs_options adapter value; "" = auto
        internal readonly string Label;
        internal readonly int RecommendedScaleCap;
        internal GpuChoice(string name, string label, int cap = 0) { Name = name; Label = label; RecommendedScaleCap = cap; }
        public override string ToString() { return Label; }
    }

    // The GPU the game renders on (gs_options adapter, read by pcsx2gs.dll). The same rules as its D3D::GetAdapterByName:
    // names are the DXGI descriptions without surrounding spaces, numbered " (2)", " (3)"... for identical cards in the
    // high-performance order (which does not change with Windows' per-app setting, so the launcher and dod.exe number
    // them alike). Auto (no adapter key) is the Windows graphics setting for dod.exe if the player made one, otherwise
    // the GPU Windows ranks first for high performance, so a PC with an integrated GPU no longer renders on it by default.
    internal static class GpuSettings
    {
        internal static int ScaleCap(string description, ulong dedicated)
        {
            string name = (description ?? "").Replace("(R)", "").Trim().ToUpperInvariant();
            if (name.Contains("INTEL") && (name.Contains("HD GRAPHICS") || name.Contains("UHD GRAPHICS")))
                return 1;
            if (name.Contains("GTX 950") || (dedicated >= (256UL << 20) && dedicated <= (2UL << 30)))
                return 2;
            return 0;
        }
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct AdapterDesc1
        {
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Description;
            public uint VendorId, DeviceId, SubSysId, Revision;
            public UIntPtr DedicatedVideoMemory, DedicatedSystemMemory, SharedSystemMemory;
            public uint LuidLow; public int LuidHigh; public uint Flags;
        }
        // Vtable order of the DXGI interfaces; the unused slots only hold the place of the methods they inherit.
        [ComImport, Guid("29038f61-3839-4626-91fd-086879011a05"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IAdapter1
        {
            void SetPrivateData(); void SetPrivateDataInterface(); void GetPrivateData(); void GetParent();
            void EnumOutputs(); void GetDesc(); void CheckInterfaceSupport();
            [PreserveSig] int GetDesc1(out AdapterDesc1 desc);
        }
        [ComImport, Guid("770aae78-f26f-4dba-a829-253c83d1b387"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IFactory1
        {
            void SetPrivateData(); void SetPrivateDataInterface(); void GetPrivateData(); void GetParent();
            void EnumAdapters(); void MakeWindowAssociation(); void GetWindowAssociation(); void CreateSwapChain(); void CreateSoftwareAdapter();
            [PreserveSig] int EnumAdapters1(uint index, out IAdapter1 adapter);
        }
        [ComImport, Guid("c1b6694f-ff09-44a9-b03c-77900a0a1d17"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        private interface IFactory6
        {
            void SetPrivateData(); void SetPrivateDataInterface(); void GetPrivateData(); void GetParent();
            void EnumAdapters(); void MakeWindowAssociation(); void GetWindowAssociation(); void CreateSwapChain(); void CreateSoftwareAdapter();
            void EnumAdapters1(); void IsCurrent();
            void IsWindowedStereoEnabled(); void CreateSwapChainForHwnd(); void CreateSwapChainForCoreWindow(); void GetSharedResourceAdapterLuid();
            void RegisterStereoStatusWindow(); void RegisterStereoStatusEvent(); void UnregisterStereoStatus(); void RegisterOcclusionStatusWindow();
            void RegisterOcclusionStatusEvent(); void UnregisterOcclusionStatus(); void CreateSwapChainForComposition();
            void GetCreationFlags(); void EnumAdapterByLuid(); void EnumWarpAdapter(); void CheckFeatureSupport();
            [PreserveSig] int EnumAdapterByGpuPreference(uint index, int preference, [In] ref Guid riid, out IAdapter1 adapter);
        }
        [DllImport("dxgi.dll")] private static extern int CreateDXGIFactory1([In] ref Guid riid, [MarshalAs(UnmanagedType.IUnknown)] out object factory);
        private const uint SoftwareAdapter = 2; // DXGI_ADAPTER_FLAG_SOFTWARE
        private const int MinimumPower = 1;     // DXGI_GPU_PREFERENCE_MINIMUM_POWER
        private const int HighPerformance = 2;  // DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE

        // Windows' graphics setting for the game (Settings → Display → Graphics), the value pcsx2gs.dll reads too:
        // HKCU\Software\Microsoft\DirectX\UserGpuPreferences, value named by dod.exe's full path, "GpuPreference=N;"
        // (1 power saving, 2 high performance, 0 or none: Windows decides). Only read.
        internal static int WindowsPreference(string folder)
        {
            try
            {
                using (var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\DirectX\UserGpuPreferences"))
                {
                    return ParsePreference(key == null ? null : key.GetValue(Path.GetFullPath(Path.Combine(folder, "dod.exe"))) as string);
                }
            }
            catch (Exception) { return 0; }
        }
        internal static int ParsePreference(string data)
        {
            int at = data == null ? -1 : data.IndexOf("GpuPreference=", StringComparison.Ordinal);
            if (at < 0) return 0;
            int value = 0;
            for (int i = at + 14; i < data.Length && data[i] >= '0' && data[i] <= '9'; i++) value = value * 10 + (data[i] - '0');
            return value;
        }

        internal static string Read(Ini ini) { string v = TextureSettings.Get(ini.Get("gs_options", ""), "adapter"); return v == "auto" ? "" : v; }
        internal static void Write(Ini ini, string name)
        {
            var keep = new List<string>();
            foreach (string item in ini.Get("gs_options", "").Split(';'))
            {
                if (item.Trim().Length == 0) continue;
                int eq = item.IndexOf('=');
                if ((eq >= 0 ? item.Substring(0, eq).Trim() : item.Trim()) != "adapter") keep.Add(item);
            }
            if (!String.IsNullOrEmpty(name)) keep.Add("adapter=" + name);
            ini.Set("gs_options", String.Join(";", keep.ToArray()));
        }

        // Adapter <index> in the order names are numbered: high performance with IDXGIFactory6 (Windows 10 1803+),
        // otherwise EnumAdapters1. Null past the last one.
        private static IAdapter1 EnumStable(IFactory1 factory, IFactory6 factory6, uint index)
        {
            IAdapter1 a;
            if (factory6 != null)
            {
                Guid adapterIid = typeof(IAdapter1).GUID;
                return factory6.EnumAdapterByGpuPreference(index, HighPerformance, ref adapterIid, out a) < 0 ? null : a;
            }
            return factory.EnumAdapters1(index, out a) < 0 ? null : a;
        }

        [DllImport("d3d11.dll")]
        private static extern int D3D11CreateDevice(IntPtr adapter, int driverType, IntPtr software, uint flags, [In] int[] levels,
            uint count, uint sdkVersion, out IntPtr device, out int level, out IntPtr context);

        // [2026-11-23] Start-up check before the game starts: can the GPU the game will render on (the saved adapter name,
        // numbered as in Choices, or auto: the first hardware GPU by Windows' graphics setting / high performance, as
        // pcsx2gs.dll picks it) create a Direct3D 11 device at feature level 10.0 or newer (the GS's minimum)? False: no
        // hardware GPU, d3d11.dll missing or device creation failed - the launcher then starts the game with the CPU
        // raster. An unexpected error in the check itself returns true (the game then tries the GS and shows its own
        // prompt), so a launcher bug never downgrades a working PC. DOD_LAUNCHER_TEST_D3D11=fail forces false (tests).
        internal static bool D3D11Works(string folder, string saved, out string detail)
        {
            if (Environment.GetEnvironmentVariable("DOD_LAUNCHER_TEST_D3D11") == "fail") { detail = "test: forced failure"; return false; }
            object raw = null;
            IAdapter1 target = null;
            string targetName = null;
            try
            {
                Guid iid = typeof(IFactory1).GUID;
                int hr = CreateDXGIFactory1(ref iid, out raw);
                if (hr < 0) { detail = "CreateDXGIFactory1 0x" + hr.ToString("X8"); return false; }
                var factory = (IFactory1)raw;
                var factory6 = raw as IFactory6;
                if (String.IsNullOrEmpty(saved))
                {
                    int windows = WindowsPreference(folder);
                    Guid adapterIid = typeof(IAdapter1).GUID;
                    for (uint i = 0; target == null; i++)
                    {
                        IAdapter1 a;
                        if (factory6 != null ? factory6.EnumAdapterByGpuPreference(i, windows == 1 ? MinimumPower : HighPerformance, ref adapterIid, out a) < 0
                                             : factory.EnumAdapters1(i, out a) < 0) break;
                        AdapterDesc1 d;
                        if (a.GetDesc1(out d) >= 0 && (d.Flags & SoftwareAdapter) == 0) { target = a; targetName = (d.Description ?? "").Trim(); }
                        else Marshal.ReleaseComObject(a);
                    }
                }
                else
                {
                    var names = new List<string>();
                    for (uint i = 0; target == null; i++)
                    {
                        IAdapter1 a = EnumStable(factory, factory6, i);
                        if (a == null) break;
                        AdapterDesc1 d;
                        bool ok = a.GetDesc1(out d) >= 0;
                        string name = ok && !String.IsNullOrEmpty(d.Description) ? d.Description.Trim() : "(Unknown)";
                        if (names.Contains(name)) { string first = name; int n = 2; do name = first + " (" + n++ + ")"; while (names.Contains(name)); }
                        names.Add(name);
                        if (ok && name == saved && (d.Flags & SoftwareAdapter) == 0) { target = a; targetName = name; }
                        else Marshal.ReleaseComObject(a);
                    }
                    if (target == null) return D3D11Works(folder, null, out detail); // a saved GPU that is gone: the GS picks auto
                }
                if (target == null) { detail = "no hardware GPU (only Windows' software renderer)"; return false; }
                IntPtr adapter = Marshal.GetComInterfaceForObject(target, typeof(IAdapter1));
                try
                {
                    int[] levels = { 0xb000, 0xa100, 0xa000 }; // 11_0, 10_1, 10_0
                    IntPtr device, context;
                    int level;
                    hr = D3D11CreateDevice(adapter, 0 /* D3D_DRIVER_TYPE_UNKNOWN: this adapter */, IntPtr.Zero, 0x20 /* BGRA support */,
                                           levels, (uint)levels.Length, 7, out device, out level, out context);
                    if (context != IntPtr.Zero) Marshal.Release(context);
                    if (device != IntPtr.Zero) Marshal.Release(device);
                    bool works = hr >= 0 && level >= 0xa000;
                    detail = targetName + ": " + (hr < 0 ? "D3D11CreateDevice 0x" + hr.ToString("X8")
                                                         : "feature level " + (level >> 12) + "." + ((level >> 8) & 0xF));
                    return works;
                }
                finally { Marshal.Release(adapter); }
            }
            catch (DllNotFoundException e) { detail = e.Message; return false; }
            catch (EntryPointNotFoundException e) { detail = e.Message; return false; }
            catch (Exception e) { detail = "check skipped: " + e.Message; return true; }
            finally
            {
                if (target != null) Marshal.ReleaseComObject(target);
                if (raw != null) Marshal.ReleaseComObject(raw);
            }
        }

        // Auto first, then every hardware GPU; a saved GPU that is not present stays listed so a save keeps it.
        internal static List<GpuChoice> Choices(string folder, string saved)
        {
            var list = new List<GpuChoice>();
            var names = new List<string>();
            string autoName = null;
            int windows = WindowsPreference(folder);
            object raw = null;
            try
            {
                Guid iid = typeof(IFactory1).GUID;
                if (CreateDXGIFactory1(ref iid, out raw) >= 0)
                {
                    var factory = (IFactory1)raw;
                    long autoLuid = 0;
                    var factory6 = raw as IFactory6;
                    if (factory6 != null)
                    {
                        Guid adapterIid = typeof(IAdapter1).GUID;
                        for (uint i = 0; ; i++)
                        {
                            IAdapter1 a;
                            if (factory6.EnumAdapterByGpuPreference(i, windows == 1 ? MinimumPower : HighPerformance, ref adapterIid, out a) < 0) break;
                            AdapterDesc1 d;
                            bool hit = a.GetDesc1(out d) >= 0 && (d.Flags & SoftwareAdapter) == 0;
                            if (hit) autoLuid = ((long)d.LuidHigh << 32) | d.LuidLow;
                            Marshal.ReleaseComObject(a);
                            if (hit) break;
                        }
                    }
                    for (uint i = 0; ; i++)
                    {
                        IAdapter1 a = EnumStable(factory, factory6, i);
                        if (a == null) break;
                        AdapterDesc1 d;
                        bool ok = a.GetDesc1(out d) >= 0;
                        Marshal.ReleaseComObject(a);
                        if (!ok) continue;
                        string name = String.IsNullOrEmpty(d.Description) ? "" : d.Description.Trim();
                        if (name.Length == 0) name = "(Unknown)";
                        if (names.Contains(name)) { string first = name; int n = 2; do name = first + " (" + n++ + ")"; while (names.Contains(name)); }
                        names.Add(name);
                        if ((d.Flags & SoftwareAdapter) != 0) continue;
                        if ((((long)d.LuidHigh << 32) | d.LuidLow) == autoLuid) autoName = name;
                        double gb = d.DedicatedVideoMemory.ToUInt64() / (1024.0 * 1024 * 1024);
                        string memory = gb >= 1 ? "，显存 " + gb.ToString("0.#", System.Globalization.CultureInfo.InvariantCulture) + " GB" : "";
                        list.Add(new GpuChoice(name, name + memory, ScaleCap(name, d.DedicatedVideoMemory.ToUInt64())));
                    }
                }
            }
            catch (Exception) { list.Clear(); autoName = null; }
            finally { if (raw != null) Marshal.ReleaseComObject(raw); }
            string auto = autoName != null ? "自动（" + autoName + "）" : "自动（高性能显卡）";
            if (windows == 1 || windows == 2) auto += "（按 Windows 图形设置）";
            var detected = list.Find(g => g.Name == autoName);
            list.Insert(0, new GpuChoice("", auto, detected == null ? 0 : detected.RecommendedScaleCap));
            if (!String.IsNullOrEmpty(saved) && !list.Exists(c => c.Name == saved)) list.Add(new GpuChoice(saved, saved + "（未找到，将自动选择）"));
            return list;
        }
    }

    // Values are raylib keyboard codes, not Windows virtual-key codes. Two
    // independent slots preserve the existing primary/alternate defaults.
    internal sealed class KeyChoice
    {
        internal readonly int Code;
        internal readonly string Label;
        internal KeyChoice(int code, string label) { Code = code; Label = label; }
        public override string ToString() { return Label; }
    }

    internal sealed class KeyboardSettings
    {
        // The last eight are the analog sticks (dod.exe key_lstick_* / key_rstick_*: full tilt while held), unset by default.
        internal static readonly string[] Names = { "up", "down", "left", "right", "cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "start", "select", "l3", "r3",
            "lstick_up", "lstick_down", "lstick_left", "lstick_right", "rstick_up", "rstick_down", "rstick_left", "rstick_right" };
        internal static readonly string[] Labels = { "十字键 ↑", "十字键 ↓", "十字键 ←", "十字键 →", "×", "○", "□", "△", "L1", "R1", "L2", "R2", "START", "SELECT", "L3", "R3",
            "左摇杆 ↑", "左摇杆 ↓", "左摇杆 ←", "左摇杆 →", "右摇杆 ↑", "右摇杆 ↓", "右摇杆 ←", "右摇杆 →" };
        internal static readonly string[] Pads = { "十字键 ↑", "十字键 ↓", "十字键 ←", "十字键 →", "A / ×", "B / ○", "X / □", "Y / △", "LB / L1", "RB / R1", "LT / L2", "RT / R2", "Menu / Options", "View / Share / Create", "左摇杆按下", "右摇杆按下",
            "左摇杆 ↑", "左摇杆 ↓", "左摇杆 ←", "左摇杆 →", "右摇杆 ↑", "右摇杆 ↓", "右摇杆 ←", "右摇杆 →" };
        internal static readonly KeyChoice[] Choices = MakeChoices();
        internal readonly int[,] Values;
        internal KeyboardSettings() { Values = new int[,] { {265,87}, {264,83}, {263,65}, {262,68}, {88,32}, {67,256}, {90,320}, {86,321}, {81,0}, {69,0}, {340,0}, {344,0}, {257,0}, {258,0}, {0,0}, {0,0},
            {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} }; }
        private KeyboardSettings(int[,] values) { Values = values; }
        internal KeyboardSettings Copy() { return new KeyboardSettings((int[,])Values.Clone()); }
        private static KeyChoice[] MakeChoices()
        {
            var keys = new List<KeyChoice>();
            keys.Add(new KeyChoice(0, "（未指定）"));
            for (int c = 65; c <= 90; c++) keys.Add(new KeyChoice(c, ((char)c).ToString()));
            for (int c = 48; c <= 57; c++) keys.Add(new KeyChoice(c, ((char)c).ToString()));
            int[] codes = {32,256,257,258,259,260,261,262,263,264,265,266,267,268,269,280,281,282,283,284,340,341,342,343,344,345,346,347,348,39,44,45,46,47,59,61,91,92,93,96};
            string[] labels = {"空格","Esc","Enter","Tab","Backspace","Insert","Delete","→","←","↓","↑","Page Up","Page Down","Home","End","Caps Lock","Scroll Lock","Num Lock","Print Screen","Pause","左 Shift","左 Ctrl","左 Alt","左 Win","右 Shift","右 Ctrl","右 Alt","右 Win","菜单键","'",",","-",".","/",";","=","[","\\","]","`"};
            for (int i = 0; i < codes.Length; i++) keys.Add(new KeyChoice(codes[i], labels[i]));
            for (int i = 0; i < 12; i++) keys.Add(new KeyChoice(290 + i, "F" + (i + 1)));
            for (int i = 0; i < 10; i++) keys.Add(new KeyChoice(320 + i, "小键盘 " + i));
            string[] keypad = {"小键盘 .", "小键盘 /", "小键盘 *", "小键盘 -", "小键盘 +", "小键盘 Enter", "小键盘 ="};
            for (int i = 0; i < keypad.Length; i++) keys.Add(new KeyChoice(330 + i, keypad[i]));
            return keys.ToArray();
        }
        internal static bool IsSupported(int code) { foreach (KeyChoice key in Choices) if (key.Code == code) return true; return false; }
        internal static string KeyName(int code) { foreach (KeyChoice key in Choices) if (key.Code == code) return key.Label; return code.ToString(); }
        internal static bool ParsePair(string text, out int first, out int second)
        {
            first = second = 0;
            string[] parts = text.Split(',');
            if (parts.Length < 1 || parts.Length > 2 || !Int32.TryParse(parts[0].Trim(), out first) || !IsSupported(first)) return false;
            return parts.Length == 1 || (Int32.TryParse(parts[1].Trim(), out second) && IsSupported(second));
        }
        internal static KeyboardSettings Load(Ini ini, out string warning)
        {
            var result = new KeyboardSettings(); warning = null;
            for (int i = 0; i < Names.Length; i++)
            {
                string value = ini.Get("key_" + Names[i], null); int first, second;
                if (value == null) continue;
                if (!ParsePair(value, out first, out second)) { warning = "键位设置有无效值：" + Labels[i] + "。当前使用默认键位；确认修改后才会写入。"; return new KeyboardSettings(); }
                result.Values[i, 0] = first; result.Values[i, 1] = second;
            }
            string conflict = result.Conflict();
            if (conflict != null) { warning = "现有键位有冲突，当前使用默认键位：" + conflict; return new KeyboardSettings(); }
            return result;
        }
        internal string Conflict()
        {
            var owners = new Dictionary<int, int>();
            for (int i = 0; i < Names.Length; i++) for (int j = 0; j < 2; j++)
            {
                int key = Values[i,j], owner;
                if (key == 0) continue;
                if (owners.TryGetValue(key, out owner) && owner != i) return KeyName(key) + " 同时分配给 " + Labels[owner] + " 和 " + Labels[i] + "。";
                owners[key] = i;
            }
            return null;
        }
        internal void Write(Ini ini) { for (int i = 0; i < Names.Length; i++) ini.Set("key_" + Names[i], Values[i,0] + "," + Values[i,1]); }
        // [2026-11-24] The row using key (buttons and stick keys), -1 = none.
        internal int OwnerOf(int key) { if (key == 0) return -1; for (int i = 0; i < Names.Length; i++) if (Values[i,0] == key || Values[i,1] == key) return i; return -1; }
    }

    // [2026-11-24] 2P keyboard keys (dod.exe p2_key_*: the 16 buttons + 8 analog stick directions, one or two keys each;
    // defaults I K J L, N M B H, U O Y P, Backspace, right Ctrl, sticks unset). dod.exe gives 1P's keys (buttons and
    // stick keys) priority and leaves them out of 2P's: Load does the same, a 1P change clears that key from 2P
    // (DodModel.SaveKeys), and 2P cannot take a 1P key.
    internal sealed class Player2Keys
    {
        internal const int Count = 24; // KeyboardSettings.Names[0..23] (16 buttons + 8 analog stick directions)
        internal readonly int[,] Values;
        internal Player2Keys() { Values = new int[,] { {73,0}, {75,0}, {74,0}, {76,0}, {78,0}, {77,0}, {66,0}, {72,0}, {85,0}, {79,0}, {89,0}, {80,0}, {259,0}, {345,0}, {0,0}, {0,0},
            {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} }; }
        private Player2Keys(int[,] values) { Values = values; }
        internal Player2Keys Copy() { return new Player2Keys((int[,])Values.Clone()); }
        internal static Player2Keys Load(Ini ini, KeyboardSettings p1, out string warning)
        {
            var result = new Player2Keys(); warning = null; bool any = false;
            for (int i = 0; i < Count; i++)
            {
                string value = ini.Get("p2_key_" + KeyboardSettings.Names[i], null); int first, second;
                if (value == null) continue;
                any = true;
                if (!KeyboardSettings.ParsePair(value, out first, out second)) { warning = "2P 键位设置有无效值：" + KeyboardSettings.Labels[i] + "。当前使用 2P 默认键位。"; result = new Player2Keys(); any = false; break; }
                result.Values[i, 0] = first; result.Values[i, 1] = second;
            }
            string conflict = any ? result.Conflict(p1) : null;
            if (conflict != null) { warning = "2P 键位有冲突，当前使用 2P 默认键位：" + conflict; result = new Player2Keys(); }
            result.ClearTaken(p1);
            return result;
        }
        // Removes the keys 1P uses; true when one was removed.
        internal bool ClearTaken(KeyboardSettings p1)
        {
            bool changed = false;
            for (int i = 0; i < Count; i++) for (int j = 0; j < 2; j++)
                if (Values[i,j] != 0 && p1.OwnerOf(Values[i,j]) >= 0) { Values[i,j] = 0; changed = true; }
            return changed;
        }
        internal string Conflict(KeyboardSettings p1)
        {
            var owners = new Dictionary<int, int>();
            for (int i = 0; i < Count; i++) for (int j = 0; j < 2; j++)
            {
                int key = Values[i,j], owner;
                if (key == 0) continue;
                int p1Row = p1.OwnerOf(key);
                if (p1Row >= 0) return KeyboardSettings.KeyName(key) + " 已分配给 1P 的 " + KeyboardSettings.Labels[p1Row] + "。";
                if (owners.TryGetValue(key, out owner) && owner != i) return KeyboardSettings.KeyName(key) + " 同时分配给 2P 的 " + KeyboardSettings.Labels[owner] + " 和 " + KeyboardSettings.Labels[i] + "。";
                owners[key] = i;
            }
            return null;
        }
        internal void Write(Ini ini) { for (int i = 0; i < Count; i++) ini.Set("p2_key_" + KeyboardSettings.Names[i], Values[i,0] + "," + Values[i,1]); }
    }

    internal static class DisplaySettings
    {
        internal static bool TrySize(string value, out Size size)
        {
            size = Size.Empty; string[] parts = value.ToLowerInvariant().Split('x'); int w, h;
            if (parts.Length != 2 || !Int32.TryParse(parts[0].Trim(), out w) || !Int32.TryParse(parts[1].Trim(), out h) || w < 1 || h < 1 || w > 16384 || h > 16384) return false;
            size = new Size(w, h); return true;
        }
    }

    // Minimal read-only ISO9660 reader: enough to identify a Dawn of Dreams disc and copy its small boot files.
    // A PS2 DVD9 whose layer 1 has its own file system (the merged release Onimusha_JP_DVD9.iso: disc A's files on
    // layer 0, disc B's own files on layer 1) is read too: Layer1Files counts that layer's files.
    internal sealed class DiscImage
    {
        internal struct Entry { internal string Path; internal long Lba, Size; }
        internal readonly string File_;
        internal readonly List<Entry> Files = new List<Entry>();
        internal string BootName;   // SLPM_662.75 (disc A) / SLPM_662.76 (disc B)
        internal int Layer1Files;   // files in a second layer's own file system (0 for a single-layer disc)
        private const int Sector = 2048;

        internal DiscImage(string path)
        {
            File_ = path;
            using (var f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                byte[] pvd = Read(f, 16, Sector);
                if (Encoding.ASCII.GetString(pvd, 1, 5) != "CD001") throw new InvalidDataException("不是 ISO9660 光盘镜像。");
                Walk(f, BitConverter.ToUInt32(pvd, 156 + 2), BitConverter.ToUInt32(pvd, 156 + 10), "/", 0, 0);
                // Layer 0's volume size ends the layer; layer 1's descriptors sit 16 sectors past its start.
                long volume = BitConverter.ToUInt32(pvd, 80), sectors = f.Length / Sector;
                foreach (long start in new[] { volume - 16, volume })
                {
                    if (start < 16 || start + 17 > sectors) continue;
                    byte[] pvd1 = Read(f, start + 16, Sector);
                    if (pvd1[0] != 1 || Encoding.ASCII.GetString(pvd1, 1, 5) != "CD001") continue;
                    int before = Files.Count;
                    Walk(f, BitConverter.ToUInt32(pvd1, 156 + 2), BitConverter.ToUInt32(pvd1, 156 + 10), "/", 0, start);
                    Layer1Files = Files.Count - before;
                    break;
                }
                foreach (Entry e in Files)
                    if (e.Path == "/SYSTEM.CNF")
                    {
                        string cnf = Encoding.ASCII.GetString(Read(f, e.Lba, (int)e.Size));
                        int at = cnf.IndexOf("cdrom0:\\", StringComparison.OrdinalIgnoreCase);
                        if (at >= 0)
                        {
                            string rest = cnf.Substring(at + 8);
                            int end = rest.IndexOfAny(new[] { ';', '\r', '\n' });
                            BootName = (end >= 0 ? rest.Substring(0, end) : rest).Trim();
                        }
                    }
            }
        }
        private static byte[] Read(FileStream f, long lba, int size)
        {
            var b = new byte[size];
            f.Seek(lba * Sector, SeekOrigin.Begin);
            int got = 0;
            while (got < size) { int n = f.Read(b, got, size - got); if (n <= 0) throw new EndOfStreamException(); got += n; }
            return b;
        }
        // baseLba: start of the layer the directory belongs to; entries get absolute sector numbers.
        private void Walk(FileStream f, long lba, long size, string prefix, int depth, long baseLba)
        {
            if (depth > 8) return;
            byte[] d = Read(f, baseLba + lba, (int)size);
            int pos = 0;
            while (pos < d.Length)
            {
                int len = d[pos];
                if (len == 0) { pos = (pos / Sector + 1) * Sector; continue; }
                long elba = BitConverter.ToUInt32(d, pos + 2), esize = BitConverter.ToUInt32(d, pos + 10);
                bool dir = (d[pos + 25] & 2) != 0;
                int nlen = d[pos + 32];
                string name = Encoding.ASCII.GetString(d, pos + 33, nlen);
                pos += len;
                if (nlen == 1 && (name[0] == '\0' || name[0] == '\x01')) continue;
                int semi = name.IndexOf(';'); if (semi >= 0) name = name.Substring(0, semi);
                if (dir) Walk(f, elba, esize, prefix + name + "/", depth + 1, baseLba);
                else Files.Add(new Entry { Path = prefix + name, Lba = baseLba + elba, Size = esize });
            }
        }
        internal string Disc { get { return BootName == "SLPM_662.75" ? "A" : BootName == "SLPM_662.76" ? "B" : null; } }
        // Both discs in one image: boots as disc A and has disc B's area data (IMAGE/3..6) in a second layer.
        internal bool Merged { get { return Disc == "A" && Layer1Files > 0; } }

        // Copies SYSTEM.CNF, the boot ELF and IMAGE/MODULES into dest (the CD root the game boots from).
        internal int ExtractBootFiles(string dest)
        {
            int n = 0;
            using (var f = new FileStream(File_, FileMode.Open, FileAccess.Read, FileShare.Read))
                foreach (Entry e in Files)
                {
                    bool want = e.Path == "/SYSTEM.CNF" || e.Path == "/" + BootName || e.Path.StartsWith("/IMAGE/MODULES/");
                    if (!want || e.Size > 16 * 1024 * 1024) continue;
                    string target = Path.Combine(dest, e.Path.TrimStart('/').Replace('/', '\\'));
                    Directory.CreateDirectory(Path.GetDirectoryName(target));
                    File.WriteAllBytes(target, Read(f, e.Lba, (int)e.Size));
                    n++;
                }
            return n;
        }
    }

    internal static class Game
    {
        internal static bool Running(string folder)
        {
            foreach (Process p in Process.GetProcessesByName("dod"))
            {
                try { if (String.Equals(Path.GetDirectoryName(p.MainModule.FileName), folder, StringComparison.OrdinalIgnoreCase)) return true; }
                catch { return true; }
            }
            return false;
        }
    }


}
