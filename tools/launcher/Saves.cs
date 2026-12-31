// The player's saves: copies of the campaign made by themselves, and a list to go back to one of them or to a save of a game together.
//   <Documents>\Alien Company\Save backups\<Steam account>\<yyyyMMdd-HHmmss>\CHSV00.ais ... contents.txt
// The first copy (what was there before the mod) is never deleted; of the others the newest `Keep` stay. Nothing is written into Steam's folder without a copy of what lies there.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;

public sealed class Saves {
    public const int Keep = 20, SlotSize = 2097152;
    static readonly Regex Own = new Regex(@"^(CHSV0[01]|MSSV\d\d|PROGRESSION)\.ais$", RegexOptions.IgnoreCase), Folder = new Regex(@"^\d{8}-\d{6}$");
    public sealed class Entry { public string Path, Title, Text; public DateTime When; public bool Set; }

    readonly Pc pc; readonly Mod mod;
    public Saves(Pc p, Mod m) { pc = p; mod = m; }
    string Remote { get { return Steam.Remote(pc); } }
    // One folder for each Steam account: <Steam>\userdata\<account>\214490\remote.
    public string Home { get { var r = Remote; return r == null || pc.Backups == null ? null : Path.Combine(pc.Backups, Path.GetFileName(Path.GetDirectoryName(Path.GetDirectoryName(r)))); } }
    static string[] Files(string folder) { return Directory.GetFiles(folder).Where(f => Own.IsMatch(Path.GetFileName(f))).OrderBy(f => f, StringComparer.OrdinalIgnoreCase).ToArray(); }
    static string Hash(byte[] b) { using (var h = System.Security.Cryptography.SHA256.Create()) return BitConverter.ToString(h.ComputeHash(b)).Replace("-", ""); }
    static byte[] Bytes(string file) {
        using (var s = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) { var b = new byte[s.Length]; int n = 0, r; while (n < b.Length && (r = s.Read(b, n, b.Length - n)) > 0) n += r; if (n != b.Length) throw new IOException("a save could not be read whole"); return b; }
    }
    static List<string> Copies(string home) { return home == null || !Directory.Exists(home) ? new List<string>() : Directory.GetDirectories(home).Where(d => Folder.IsMatch(Path.GetFileName(d)) && File.Exists(Path.Combine(d, "contents.txt"))).OrderBy(d => d, StringComparer.Ordinal).ToList(); }

    // A copy of the campaign's saves. Its folder; null when there is nothing to copy, the newest copy is the same, or the game is open and may be writing.
    public string Backup() {
        if (mod != null && pc.Running(mod.Game)) return null;
        var from = Remote; var home = Home; if (from == null || home == null) return null;
        var files = Files(from); if (files.Length == 0) return null;
        var data = files.Select(f => new { Name = Path.GetFileName(f), Bytes = Bytes(f), Time = File.GetLastWriteTimeUtc(f) }).ToList();
        var contents = string.Join("\r\n", data.Select(d => d.Name + " " + d.Bytes.Length + " " + Hash(d.Bytes))) + "\r\n";
        var before = Copies(home); if (before.Count > 0 && File.ReadAllText(Path.Combine(before[before.Count - 1], "contents.txt")) == contents) return null;
        Directory.CreateDirectory(home); foreach (var d in Directory.GetDirectories(home, "unfinished-*")) Directory.Delete(d, true);
        var when = pc.Now(); while (Directory.Exists(Path.Combine(home, when.ToString("yyyyMMdd-HHmmss")))) when = when.AddSeconds(1);
        var name = when.ToString("yyyyMMdd-HHmmss"); var part = Path.Combine(home, "unfinished-" + name); Directory.CreateDirectory(part);
        foreach (var d in data) { var f = Path.Combine(part, d.Name); File.WriteAllBytes(f, d.Bytes); File.SetLastWriteTimeUtc(f, d.Time); if (Hash(Bytes(f)) != Hash(d.Bytes)) throw new IOException("the copy of " + d.Name + " is not the same"); }
        File.WriteAllText(Path.Combine(part, "contents.txt"), contents); var to = Path.Combine(home, name); Directory.Move(part, to);
        var all = Copies(home); for (int i = 1; i < all.Count - Keep; ++i) Directory.Delete(all[i], true);
        return to;
    }

    static readonly Dictionary<string, string> Places = new Dictionary<string, string> {
        { "BSP_TORRENS", "the Torrens" }, { "HAB_AIRPORT", "Spaceflight Terminal" }, { "TECH_HUB", "Lorenz SysTech Spire" }, { "TECH_COMMS", "Seegson Communications" }, { "SCI_HUB", "Scimed Tower" },
        { "SCI_HOSPITALUPPER", "San Cristobal Medical Facility" }, { "SCI_HOSPITALLOWER", "San Cristobal Medical Facility" }, { "SCI_ANDROIDLAB", "Seegson Synthetics" }, { "HAB_SHOPPINGCENTRE", "Solomons Galleria" } };
    static string Say(DateTime t) { return t.ToString("d MMMM, HH:mm", CultureInfo.InvariantCulture); }
    static DateTime Stamp(string name) { return DateTime.ParseExact(name.Substring(0, 15), "yyyyMMdd-HHmmss", CultureInfo.InvariantCulture); }

    // Newest first: the copies of the campaign, and the saves of games together that the mod keeps in aimp-share.
    public List<Entry> List() {
        var all = new List<Entry>(); var copies = Copies(Home);
        for (int i = 0; i < copies.Count; ++i) {
            var newest = Files(copies[i]).Where(f => Path.GetFileName(f).StartsWith("CHSV", StringComparison.OrdinalIgnoreCase)).Select(f => File.GetLastWriteTime(f)).DefaultIfEmpty(DateTime.MinValue).Max();
            var t = Stamp(Path.GetFileName(copies[i]));
            all.Add(new Entry { Path = copies[i], When = t, Set = true, Title = "Your campaign, copied " + Say(t),
                Text = (i == 0 ? "The first copy; it is always kept. " : "") + (newest == DateTime.MinValue ? "Mission saves only." : "Last played " + newest.ToString("d MMMM yyyy, HH:mm", CultureInfo.InvariantCulture) + ".") });
        }
        try {
            foreach (var f in mod == null ? new string[0] : Directory.GetFiles(Path.Combine(mod.Game, @"aimp-share\saves"), "*.ais")) {
                var n = Path.GetFileName(f); if (!Mod.SharedSave.IsMatch(n) || new FileInfo(f).Length != SlotSize) continue;
                var m = Regex.Match(n, @"^\d{8}-\d{6}_([A-Z0-9_]+)_(station|checkpoint|join)_(host|friend)\.ais$"); string place; if (!Places.TryGetValue(m.Groups[1].Value, out place)) place = m.Groups[1].Value; var t = Stamp(n);
                all.Add(new Entry { Path = f, When = t, Title = "Together, " + Say(t), Text = place + ". " + (m.Groups[2].Value == "station" ? "Saved at a save station" : m.Groups[2].Value == "join" ? "The moment the friend joined" : "Saved by the story") + (m.Groups[3].Value == "host" ? "; you were the host." : "; your friend was the host.") });
            }
        } catch (DirectoryNotFoundException) { }
        return all.OrderByDescending(e => e.When).ToList();
    }

    // That save becomes the campaign: "Continue" in the game goes on from it. What lies there now is copied first; if anything goes wrong it is put back.
    public void Use(Entry e) {
        if (mod != null && pc.Running(mod.Game)) throw new Fault("Close Alien: Isolation first, then try again.");
        var to = Remote; if (to == null) throw new Fault("Steam has no saves of this game on this PC yet. Start the game once and save, then try again.");
        var write = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        try {
            if (e.Set) {
                var known = File.ReadAllLines(Path.Combine(e.Path, "contents.txt")).Select(l => l.Split(' ')).Where(p => p.Length == 3).ToDictionary(p => p[0], p => p[2], StringComparer.OrdinalIgnoreCase);
                foreach (var f in Files(e.Path)) { var b = Bytes(f); string h; if (!known.TryGetValue(Path.GetFileName(f), out h) || h != Hash(b)) throw new Fault("This copy is damaged (" + Path.GetFileName(f) + "). Nothing was changed."); write[Path.GetFileName(f)] = b; }
                if (write.Count == 0 || write.Count != known.Count) throw new Fault("This copy is not complete. Nothing was changed.");
            } else {
                // Both of the game's two slots: whichever it takes for the newest, it is this one.
                var b = Bytes(e.Path); if (b.Length != SlotSize || b.All(x => x == 0)) throw new Fault("This save is damaged. Nothing was changed."); write["CHSV00.ais"] = write["CHSV01.ais"] = b;
            }
        } catch (IOException) { throw new Fault("This save is not there any more. Nothing was changed."); }
        var had = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        try { Backup(); foreach (var f in Files(to)) had[Path.GetFileName(f)] = Bytes(f); }
        catch (Exception x) { throw new Fault("Your saves could not be copied first, so nothing was changed: " + x.Message); }
        try { foreach (var w in write) { var f = Path.Combine(to, w.Key); File.WriteAllBytes(f, w.Value); if (Hash(Bytes(f)) != Hash(w.Value)) throw new IOException(w.Key + " was not written whole"); } }
        catch (Exception x) {
            foreach (var w in write.Keys) try { var f = Path.Combine(to, w); if (had.ContainsKey(w)) File.WriteAllBytes(f, had[w]); else File.Delete(f); } catch { }
            throw new Fault("That did not work, your saves are as they were: " + x.Message);
        }
    }
}
