using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace DodLauncher
{
    internal sealed class ImportProgress
    {
        internal int Percent;
        internal string Message;
        internal ImportProgress(int percent, string message) { Percent = percent; Message = message; }
    }

    internal sealed class ImportResult
    {
        internal int Installed, Protected, Existing;
        internal string Backup, Destination;
    }

    // Import only data understood by this port. Archive entries are never executed,
    // and no archive paths are used as destination paths.
    internal static class ContentImport
    {
        internal const string SaveId = "BISLPM-66275";
        private const long MiB = 1024 * 1024;
        private static readonly Regex TextureName = new Regex(
            @"^([0-9a-f]{1,16})(?:-([0-9a-f]{1,16}))?(?:-r([0-9a-f]{1,16}|[0-9]+x[0-9]+))?-([0-9a-f]{8})\.(dds|png)$", RegexOptions.IgnoreCase);

        private sealed class Input : IDisposable
        {
            internal readonly List<Item> Files = new List<Item>();
            private readonly List<IDisposable> handles = new List<IDisposable>();
            private long bytes;
            private int entries;
            internal void AddZip(string path, long limit, CancellationToken token)
            {
                if (!String.Equals(Path.GetExtension(path), ".zip", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("请选择 ZIP 压缩包；其他格式请先解压后重新压缩为 ZIP。");
                var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
                handles.Add(stream);
                var zip = new ZipArchive(stream, ZipArchiveMode.Read, true); handles.Add(zip);
                foreach (ZipArchiveEntry entry in zip.Entries)
                {
                    token.ThrowIfCancellationRequested();
                    if (++entries > 30000) throw new InvalidDataException("压缩包内的文件数量过多。");
                    string name = SafeName(entry.FullName);
                    uint attributes = unchecked((uint)entry.ExternalAttributes);
                    uint kind = (attributes >> 16) & 0xF000;
                    if (kind == 0xA000 || (attributes & 0x400) != 0 || (kind != 0 && kind != 0x8000 && kind != 0x4000))
                        throw new InvalidDataException("不支持压缩包中的链接或特殊文件。");
                    if (entry.FullName.EndsWith("/") || entry.FullName.EndsWith("\\")) continue;
                    bytes = checked(bytes + entry.Length);
                    if (entry.Length < 0 || bytes > limit) throw new InvalidDataException("压缩包解压后的大小超过导入限制。");
                    ZipArchiveEntry captured = entry;
                    Files.Add(new Item { Name = name, Source = Path.GetFileName(path) + "/" + name, Length = entry.Length, Open = delegate { return captured.Open(); } });
                }
            }
            internal void AddFolder(string path, CancellationToken token) { Walk(Path.GetFullPath(path), "", 0, token); }
            private void Walk(string path, string prefix, int depth, CancellationToken token)
            {
                token.ThrowIfCancellationRequested(); NoLinks(path);
                if (depth > 12) throw new InvalidDataException("存档文件夹层级过深，请直接选择存档所在的文件夹。");
                foreach (string child in Directory.EnumerateFileSystemEntries(path))
                {
                    token.ThrowIfCancellationRequested();
                    if (++entries > 10000) throw new InvalidDataException("文件夹内容过多，请直接选择存档所在的文件夹。");
                    NoLinks(child);
                    string name = SafeName(prefix + Path.GetFileName(child));
                    if (Directory.Exists(child)) Walk(child, name + "/", depth + 1, token);
                    else
                    {
                        var file = new FileInfo(child); bytes = checked(bytes + file.Length);
                        if (bytes > 64 * MiB) throw new InvalidDataException("存档文件夹超过 64 MB，请只选择存档数据。");
                        string captured = child;
                        Files.Add(new Item { Name = name, Source = child, Length = file.Length, Open = delegate { return new FileStream(captured, FileMode.Open, FileAccess.Read, FileShare.Read); } });
                    }
                }
            }
            public void Dispose() { for (int i = handles.Count - 1; i >= 0; i--) handles[i].Dispose(); }
        }

        private sealed class Item
        {
            internal string Name, Source, Canonical;
            internal long Length;
            internal int Rank, Alpha;
            internal Func<Stream> Open;
        }

        internal static string SafeName(string name)
        {
            string normalized = name.Replace('\\', '/');
            if (normalized.EndsWith("/")) normalized = normalized.Substring(0, normalized.Length - 1);
            if (normalized.Length == 0 || normalized.Length > 1000) throw new InvalidDataException("压缩包包含无效路径。");
            foreach (string part in normalized.Split('/'))
            {
                if (part.Length == 0 || part == "." || part == ".." || part.EndsWith(".") || part.EndsWith(" ") ||
                    part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || Regex.IsMatch(part, @"^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)", RegexOptions.IgnoreCase))
                    throw new InvalidDataException("压缩包包含不安全或不兼容的路径：" + name);
            }
            return normalized;
        }

        private static void NoLinks(string path)
        {
            string cursor = Path.GetFullPath(path);
            while (!String.IsNullOrEmpty(cursor))
            {
                try
                {
                    if ((File.GetAttributes(cursor) & FileAttributes.ReparsePoint) != 0)
                        throw new IOException("导入位置包含链接或重定向文件夹，请使用普通文件夹：" + cursor);
                }
                catch (FileNotFoundException) { }
                catch (DirectoryNotFoundException) { }
                cursor = Path.GetDirectoryName(cursor);
            }
        }

        private static FileStream Lock(string folder)
        {
            NoLinks(folder);
            string path = Path.Combine(folder, ".launcher-import.lock"); NoLinks(path);
            return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
        }

        private static void RequireClosed(string folder)
        {
            if (Game.Running(folder)) throw new IOException("请先关闭游戏，再安装纹理或导入存档。");
        }

        private static void Space(string path, long bytes)
        {
            var drive = new DriveInfo(Path.GetPathRoot(Path.GetFullPath(path)));
            if (!drive.IsReady || drive.AvailableFreeSpace < bytes + 32 * MiB)
                throw new IOException("磁盘空间不足，请至少预留 " + ((bytes + 32 * MiB + MiB - 1) / MiB) + " MB 可用空间。");
        }

        private static string Stage(string parent)
        {
            NoLinks(parent); Directory.CreateDirectory(parent);
            string stage = Path.Combine(parent, ".import-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage); return stage;
        }

        private static void CleanStage(string parent, string stage)
        {
            // Only delete a staging directory created by this operation, never source data.
            if (!Directory.Exists(stage)) return;
            if (!String.Equals(Path.GetDirectoryName(Path.GetFullPath(stage)), Path.GetFullPath(parent), StringComparison.OrdinalIgnoreCase) ||
                !Regex.IsMatch(Path.GetFileName(stage), @"^\.import-[0-9a-f]{32}$")) throw new IOException("临时目录校验失败。");
            NoLinks(stage);
            foreach (string p in Directory.EnumerateFileSystemEntries(stage))
            {
                NoLinks(p);
                if (Directory.Exists(p)) throw new IOException("临时目录出现非预期子目录，已保留供检查。");
            }
            Directory.Delete(stage, true);
        }

        private sealed class Copier
        {
            private readonly long total;
            private long done;
            private int last = Environment.TickCount;
            private readonly IProgress<ImportProgress> progress;
            private readonly CancellationToken token;
            internal Copier(long total, IProgress<ImportProgress> progress, CancellationToken token) { this.total = total; this.progress = progress; this.token = token; }
            internal void Copy(Item item, string dest)
            {
                byte[] buffer = new byte[128 * 1024]; long written = 0;
                using (Stream source = item.Open())
                using (var output = new FileStream(dest, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    int n;
                    while ((n = source.Read(buffer, 0, buffer.Length)) > 0)
                    {
                        token.ThrowIfCancellationRequested(); written += n;
                        if (written > item.Length) throw new InvalidDataException("文件展开大小与记录不一致：" + item.Name);
                        output.Write(buffer, 0, n); done += n;
                        if (unchecked(Environment.TickCount - last) > 100 || done == total)
                        {
                            last = Environment.TickCount;
                            if (progress != null) progress.Report(new ImportProgress(total == 0 ? 0 : (int)(done * 95 / total), "正在准备 " + Path.GetFileName(item.Name)));
                        }
                    }
                    if (written != item.Length) throw new InvalidDataException("文件不完整：" + item.Name);
                    output.Flush(true);
                }
            }
        }

        private static HashSet<string> ProtectedHashes()
        {
            var hashes = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            using (Stream data = Assembly.GetExecutingAssembly().GetManifestResourceStream("DodLauncher.LocalizedTextureHashes"))
            {
                if (data == null) throw new InvalidDataException("启动器缺少汉化保护清单，请重新安装启动器。");
                using (var reader = new StreamReader(data))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null) if (Regex.IsMatch(line, "^[0-9a-f]{16}$")) hashes.Add(line);
                }
            }
            if (hashes.Count < 10000) throw new InvalidDataException("启动器的汉化保护清单不完整。");
            return hashes;
        }

        internal static string CanonicalTexture(string name, out string hash, out int alpha)
        {
            Match m = TextureName.Match(Path.GetFileName(name)); hash = ""; alpha = 0;
            if (!m.Success) return null;
            hash = m.Groups[1].Value.ToLowerInvariant().PadLeft(16, '0');
            // The renderer formats hashes without leading zeroes.
            string texture = Convert.ToUInt64(m.Groups[1].Value, 16).ToString("x");
            string clut = m.Groups[2].Success ? Convert.ToUInt64(m.Groups[2].Value, 16).ToString("x") : "0";
            uint bits = Convert.ToUInt32(m.Groups[4].Value, 16); alpha = (bits & (1 << 14)) != 0 ? 1 : 0;
            string region = m.Groups[3].Value.ToLowerInvariant();
            if (region.Length > 0)
            {
                int width, height;
                if (region.Contains("x"))
                {
                    string[] dims = region.Split('x');
                    if (!Int32.TryParse(dims[0], out width) || !Int32.TryParse(dims[1], out height)) throw new InvalidDataException("纹理区域尺寸无效。");
                }
                else
                {
                    ulong value = Convert.ToUInt64(region, 16);
                    width = unchecked((short)(value >> 16)) - unchecked((short)value);
                    height = unchecked((short)(value >> 48)) - unchecked((short)(value >> 32));
                }
                if (width < 0 || height < 0 || width > 16384 || height > 16384) throw new InvalidDataException("纹理区域尺寸无效。");
                region = "-r" + width + "x" + height;
            }
            return texture + "-" + clut + region + "-" + (bits & ~(1u << 14)).ToString("x8") + "." + m.Groups[5].Value.ToLowerInvariant();
        }

        private static int Rank(string source)
        {
            source = source.ToUpperInvariant();
            return source.Contains("SLUS-21180") ? 0 : source.Contains("SLUS-21362") ? 2 : 1;
        }

        private static void ValidateTexture(string path)
        {
            byte[] b = new byte[148]; int length; long fileLength;
            using (var stream = File.OpenRead(path)) { length = stream.Read(b, 0, b.Length); fileLength = stream.Length; }
            if (Path.GetExtension(path) == ".dds")
            {
                if (length < 128 || Encoding.ASCII.GetString(b, 0, 4) != "DDS " || BitConverter.ToUInt32(b, 4) != 124 ||
                    BitConverter.ToUInt32(b, 76) != 32 || (Encoding.ASCII.GetString(b, 84, 4) == "DX10" && length < 148))
                    throw new InvalidDataException("DDS 纹理文件不完整：" + Path.GetFileName(path));
                uint h = BitConverter.ToUInt32(b, 12), w = BitConverter.ToUInt32(b, 16);
                if (w == 0 || h == 0 || w > 16384 || h > 16384) throw new InvalidDataException("DDS 纹理尺寸不受支持。");
                string fourCC = Encoding.ASCII.GetString(b, 84, 4);
                long header = fourCC == "DX10" ? 148 : 128, surface = 1;
                int block = fourCC == "DXT1" || fourCC == "ATI1" || fourCC == "BC4U" ? 8 :
                    fourCC == "DXT3" || fourCC == "DXT5" || fourCC == "ATI2" || fourCC == "BC5U" ? 16 : 0;
                if (fourCC == "DX10") {
                    uint format = BitConverter.ToUInt32(b, 128);
                    if ((format >= 70 && format <= 72) || (format >= 79 && format <= 81)) block = 8;
                    else if ((format >= 73 && format <= 78) || (format >= 82 && format <= 84) || (format >= 94 && format <= 99)) block = 16;
                }
                if (block > 0) surface = Math.Max(1, (w + 3) / 4) * (long)Math.Max(1, (h + 3) / 4) * block;
                else if ((BitConverter.ToUInt32(b, 80) & 0x40) != 0) surface = w * (long)h * ((BitConverter.ToUInt32(b, 88) + 7) / 8);
                if (fileLength < header + Math.Max(1, surface)) throw new InvalidDataException("DDS 纹理像素数据不完整：" + Path.GetFileName(path));
            }
            else if (length < 33 || BitConverter.ToUInt64(b, 0) != 0x0A1A0A0D474E5089UL || Encoding.ASCII.GetString(b, 12, 4) != "IHDR")
                throw new InvalidDataException("PNG 纹理文件不完整：" + Path.GetFileName(path));
            else
            {
                long w = ((long)b[16] << 24) | ((long)b[17] << 16) | ((long)b[18] << 8) | b[19];
                long h = ((long)b[20] << 24) | ((long)b[21] << 16) | ((long)b[22] << 8) | b[23];
                if (w == 0 || h == 0 || w > 16384 || h > 16384 || fileLength < 57) throw new InvalidDataException("PNG 纹理尺寸或数据无效。");
            }
        }

        internal static bool HasTextures(string folder)
        {
            string dir = Path.Combine(TextureSettings.PackFolder(folder), "replacements");
            if (!Directory.Exists(dir)) return false;
            foreach (string file in Directory.EnumerateFiles(dir)) if (TextureName.IsMatch(Path.GetFileName(file))) return true;
            return false;
        }

        internal static ImportResult InstallTextures(string folder, string[] archives, IProgress<ImportProgress> progress, CancellationToken token)
        {
            RequireClosed(folder);
            using (var locked = Lock(folder))
            using (var input = new Input())
            {
                if (progress != null) progress.Report(new ImportProgress(0, "正在检查纹理包与汉化保护清单…"));
                foreach (string archive in archives) input.AddZip(archive, 64 * 1024 * MiB, token);
                var protectedHashes = ProtectedHashes();
                var chosen = new SortedDictionary<string, Item>(StringComparer.OrdinalIgnoreCase);
                var result = new ImportResult { Destination = TextureSettings.PackFolder(folder) };
                foreach (Item item in input.Files)
                {
                    string hash; int alpha;
                    string canonical = CanonicalTexture(item.Name, out hash, out alpha);
                    if (canonical == null) continue;
                    if (protectedHashes.Contains(hash)) { result.Protected++; continue; }
                    if (item.Length < 33 || item.Length > 256 * MiB) throw new InvalidDataException("纹理文件大小异常：" + item.Name);
                    item.Canonical = canonical; item.Rank = Rank(item.Name);
                    if (item.Rank == 1) item.Rank = Rank(item.Source);
                    item.Alpha = alpha;
                    Item current;
                    if (!chosen.TryGetValue(canonical, out current) || item.Rank < current.Rank ||
                        (item.Rank == current.Rank && (item.Alpha > current.Alpha || (item.Alpha == current.Alpha && String.CompareOrdinal(item.Source, current.Source) < 0)))) chosen[canonical] = item;
                }
                if (chosen.Count == 0) throw new InvalidDataException("未找到可安装的高清纹理。请选择新鬼武者纹理包 ZIP（内含以哈希命名的 DDS / PNG）。");
                string parent = result.Destination, dest = Path.Combine(parent, "replacements"); NoLinks(dest);
                var pending = new List<Item>(); long total = 0;
                foreach (Item item in chosen.Values)
                {
                    string path = Path.Combine(dest, item.Canonical); NoLinks(path);
                    if (File.Exists(path)) { result.Existing++; continue; }
                    pending.Add(item); total += item.Length;
                }
                Space(parent, total);
                string stage = Stage(parent); var committed = new List<string>(); bool retain = false;
                try
                {
                    var copier = new Copier(total, progress, token);
                    foreach (Item item in pending) { copier.Copy(item, Path.Combine(stage, item.Canonical)); ValidateTexture(Path.Combine(stage, item.Canonical)); }
                    token.ThrowIfCancellationRequested(); RequireClosed(folder); NoLinks(dest); Directory.CreateDirectory(dest);
                    if (progress != null) progress.Report(new ImportProgress(97, "正在完成安装，请稍候…"));
                    // Once the commit starts, cancellation waits until it finishes. No existing texture is overwritten.
                    foreach (Item item in pending)
                    {
                        string path = Path.Combine(dest, item.Canonical); NoLinks(path);
                        File.Move(Path.Combine(stage, item.Canonical), path); committed.Add(path);
                    }
                    result.Installed = committed.Count;
                    return result;
                }
                catch
                {
                    try { foreach (string path in committed) File.Move(path, Path.Combine(stage, Path.GetFileName(path))); }
                    catch { retain = true; throw new IOException("安装中断，部分文件未能回退。请保留临时目录并联系维护者：" + stage); }
                    throw;
                }
                finally { if (!retain) CleanStage(parent, stage); }
            }
        }

        internal static string SaveRoot(string folder)
        {
            string setting = new Ini(Path.Combine(folder, "dod.ini")).Get("savedata", "savedata");
            return Path.GetFullPath(Path.Combine(folder, setting));
        }

        internal static ImportResult ImportSave(string folder, string source, bool zip, IProgress<ImportProgress> progress, CancellationToken token)
        {
            RequireClosed(folder);
            using (var locked = Lock(folder))
            using (var input = new Input())
            {
                if (progress != null) progress.Report(new ImportProgress(0, "正在检查存档…"));
                if (zip) input.AddZip(source, 64 * MiB, token); else input.AddFolder(source, token);
                var candidates = new List<Item>();
                foreach (Item item in input.Files) if (String.Equals(Path.GetFileName(item.Name), SaveId, StringComparison.OrdinalIgnoreCase)) candidates.Add(item);
                if (candidates.Count == 0) throw new InvalidDataException("未找到本游戏的存档（BISLPM-66275）。请选择 PC 存档文件夹或其 ZIP；PS2 整张记忆卡、即时存档及其他地区存档需先转换。");
                if (candidates.Count > 1) throw new InvalidDataException("包含多份存档，无法确定要导入哪一份。请解压后直接选择其中一个 BISLPM-66275 文件夹。");
                Item data = candidates[0]; string prefix = data.Name.Substring(0, data.Name.Length - SaveId.Length);
                var files = new Dictionary<string, Item>(StringComparer.OrdinalIgnoreCase);
                foreach (Item item in input.Files)
                {
                    if (!item.Name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)) continue;
                    string leaf = item.Name.Substring(prefix.Length);
                    if (leaf.Contains("/")) continue;
                    if (files.ContainsKey(leaf)) throw new InvalidDataException("存档内含重复文件名。");
                    files.Add(leaf, item);
                }
                Item icon;
                if (data.Length != 243360 || !files.TryGetValue("icon.sys", out icon) || icon.Length != 964)
                    throw new InvalidDataException("存档大小或 icon.sys 不符合本游戏格式，请提供完整存档文件夹。");
                byte[] header = new byte[964];
                using (Stream s = icon.Open())
                {
                    int read = 0, n; while (read < header.Length && (n = s.Read(header, read, header.Length - read)) > 0) read += n;
                    if (read != header.Length || Encoding.ASCII.GetString(header, 0, 4) != "PS2D") throw new InvalidDataException("icon.sys 无效。");
                }
                var selected = new SortedDictionary<string, Item>(StringComparer.OrdinalIgnoreCase);
                selected[SaveId] = data; selected["icon.sys"] = icon;
                foreach (int offset in new[] { 260, 324, 388 })
                {
                    int end = Array.IndexOf(header, (byte)0, offset, 64);
                    if (end < 0) throw new InvalidDataException("存档图标名称无效。");
                    if (end == offset) continue;
                    string leaf = Encoding.ASCII.GetString(header, offset, end - offset); SafeName(leaf);
                    Item image;
                    if (leaf.Contains("/") || leaf.Contains("\\") || !files.TryGetValue(leaf, out image) || image.Length < 16 || image.Length > 4 * MiB)
                        throw new InvalidDataException("存档缺少有效图标：" + leaf);
                    selected[leaf] = image;
                }
                if (selected.Count < 3) throw new InvalidDataException("存档未包含图标资源。");
                string root = SaveRoot(folder), parent = Path.Combine(root, "mc0"), target = Path.Combine(parent, SaveId);
                NoLinks(target); long total = 0; foreach (Item item in selected.Values) total += item.Length; Space(root, total);
                string stage = Stage(parent), backup = null; bool retain = false;
                try
                {
                    var copier = new Copier(total, progress, token);
                    foreach (KeyValuePair<string, Item> pair in selected) copier.Copy(pair.Value, Path.Combine(stage, pair.Key));
                    token.ThrowIfCancellationRequested(); RequireClosed(folder); NoLinks(target);
                    if (progress != null) progress.Report(new ImportProgress(97, "正在备份并导入存档…"));
                    if (Directory.Exists(target))
                    {
                        string backups = Path.Combine(root, "import-backups"); NoLinks(backups); Directory.CreateDirectory(backups);
                        backup = Path.Combine(backups, DateTime.Now.ToString("yyyyMMdd-HHmmss-fff") + "-" + Guid.NewGuid().ToString("N").Substring(0, 8));
                        Directory.CreateDirectory(backup);
                        Directory.Move(target, Path.Combine(backup, SaveId));
                    }
                    try { Directory.Move(stage, target); }
                    catch
                    {
                        if (backup != null)
                        {
                            try { Directory.Move(Path.Combine(backup, SaveId), target); }
                            catch { retain = true; throw new IOException("导入失败且无法自动还原。原存档仍保存在：" + backup); }
                        }
                        throw;
                    }
                    return new ImportResult { Installed = selected.Count, Backup = backup, Destination = target };
                }
                finally { if (!retain) CleanStage(parent, stage); }
            }
        }
    }
}
