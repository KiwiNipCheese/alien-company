// Alien Company launcher: everything that is not the window. C# 5, .NET Framework 4.5 or later (in every Windows 10 and 11).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

// What the launcher knows of this PC. The tests make one up; nothing below asks Windows by itself.
public sealed class Pc {
    public string Steam, Kit, SystemXInput, Desktop, Remembered, UserName, ComputerName, Backups;
    public Func<DateTime> Now = () => DateTime.Now;
    public uint ActiveAccount;
    public Func<string, bool> Running = GameRunning;

    public static Pc This() {
        var p = new Pc();
        p.Steam = (Reg(Registry.CurrentUser, @"Software\Valve\Steam", "SteamPath") ??
                   Reg(Registry.LocalMachine, @"SOFTWARE\WOW6432Node\Valve\Steam", "InstallPath") ??
                   Reg(Registry.LocalMachine, @"SOFTWARE\Valve\Steam", "InstallPath")) as string;
        if (p.Steam != null) p.Steam = p.Steam.Replace('/', '\\');
        var user = Reg(Registry.CurrentUser, @"Software\Valve\Steam\ActiveProcess", "ActiveUser");
        if (user is int) p.ActiveAccount = unchecked((uint)(int)user);
        // The zip shows the launcher and the guide; the rest is in the folder "files".
        p.Kit = KitBeside(AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\'));
        var windows = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        p.SystemXInput = Path.Combine(windows, Environment.Is64BitOperatingSystem ? "SysWOW64" : "System32", "xinput1_3.dll");
        p.Desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
        p.Remembered = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AlienCompany", "game.txt");
        var papers = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments); p.Backups = papers.Length == 0 ? null : Path.Combine(papers, "Alien Company", "Save backups");
        p.UserName = Environment.UserName; p.ComputerName = Environment.MachineName;
        return p;
    }
    public static string KitBeside(string launcher) { var f = Path.Combine(launcher, "files"); return File.Exists(Path.Combine(f, "xinput1_3.dll")) ? f : launcher; }
    static object Reg(RegistryKey root, string path, string name) {
        try { using (var k = root.OpenSubKey(path)) return k == null ? null : k.GetValue(name); } catch { return null; }
    }
    static bool GameRunning(string game) {
        var exe = Path.GetFullPath(Path.Combine(game, "AI.exe"));
        foreach (var p in Process.GetProcessesByName("AI")) using (p) {
            try { if (string.Equals(Path.GetFullPath(p.MainModule.FileName), exe, StringComparison.OrdinalIgnoreCase)) return true; } catch { }
        }
        return false;
    }
}

public static class Steam {
    public const long IdBase = 76561197960265728L;
    public static bool IsGame(string folder) { return !string.IsNullOrEmpty(folder) && File.Exists(Path.Combine(folder, "AI.exe")); }

    public static string FindGame(Pc pc) {
        try { if (File.Exists(pc.Remembered)) { var f = File.ReadAllText(pc.Remembered).Trim(); if (IsGame(f)) return f; } } catch { }
        if (IsGame(pc.Kit)) return pc.Kit;
        if (string.IsNullOrEmpty(pc.Steam)) return null;
        var libraries = new List<string> { pc.Steam };
        var vdf = Path.Combine(pc.Steam, @"steamapps\libraryfolders.vdf");
        try {
            if (File.Exists(vdf)) foreach (Match m in Regex.Matches(File.ReadAllText(vdf), "\"path\"\\s*\"([^\"]+)\""))
                libraries.Add(m.Groups[1].Value.Replace(@"\\", @"\"));
        } catch { }
        foreach (var l in libraries) {
            try { var g = Path.Combine(l, @"steamapps\common\Alien Isolation"); if (IsGame(g)) return g; } catch { }
        }
        return null;
    }
    public static void Remember(Pc pc, string game) {
        Directory.CreateDirectory(Path.GetDirectoryName(pc.Remembered)); File.WriteAllText(pc.Remembered, game);
    }

    // Where Steam keeps this account's saves of the game; null = none on this PC.
    public static string Remote(Pc pc) {
        if (string.IsNullOrEmpty(pc.Steam)) return null;
        var users = Path.Combine(pc.Steam, "userdata");
        string remote = null;
        if (pc.ActiveAccount != 0) remote = Path.Combine(users, pc.ActiveAccount.ToString(), "214490", "remote");
        if (remote == null || !Directory.Exists(remote)) {
            remote = null;
            try {
                // Steam is not running: the account that saved last.
                remote = Directory.GetDirectories(users).Select(d => Path.Combine(d, "214490", "remote")).Where(Directory.Exists)
                    .OrderByDescending(d => Directory.GetFiles(d, "*.ais").Select(f => File.GetLastWriteTimeUtc(f)).DefaultIfEmpty(DateTime.MinValue).Max())
                    .FirstOrDefault();
            } catch { }
        }
        return remote;
    }
    // The missions this account has a "Load Mission Save" entry for.
    public static List<int> Missions(Pc pc) {
        var found = new List<int>(); var remote = Remote(pc); if (remote == null) return found;
        for (int i = 1; i <= 18; ++i) if (File.Exists(Path.Combine(remote, "MSSV" + i.ToString("00") + ".ais"))) found.Add(i);
        return found;
    }
    public static readonly string[] MissionNames = { "", "Closing the Book", "Welcome to Sevastopol", "Encounters", "Seegson Communications",
        "The Quarantine", "The Outbreak", "Seegson Synthetics", "Haven", "The Beacon", "The Trap", "Hazard Containment", "Synthetic Solution",
        "Consultation", "The Descent", "The Message", "Transmission", "Desolation", "Tomorrow, Together" };
}

// aimp.ini, changed line by line: comments, order and line ends stay. Latin-1 keeps every byte as it is.
public sealed class Ini {
    public static readonly Encoding Bytes = Encoding.GetEncoding(28591);
    readonly List<string> lines; readonly string eol;
    public Ini(string text) {
        eol = text.Contains("\r\n") || !text.Contains("\n") ? "\r\n" : "\n";
        lines = new List<string>(text.Split('\n'));      // a "\r" stays at the end of its line
    }
    public static Ini Load(string path) { return new Ini(File.ReadAllText(path, Bytes)); }
    public string Text { get { return string.Join("\n", lines); } }
    public void Save(string path) {
        if (File.Exists(path)) File.Copy(path, path + ".bak", true);
        var part = path + ".new"; File.WriteAllText(part, Text, Bytes);
        if (File.Exists(path)) File.Replace(part, path, null); else File.Move(part, path);
    }
    // The first line of the section and of the key counts, as for GetPrivateProfileString.
    bool Section(string name, out int from, out int to) {
        from = to = -1;
        for (int i = 0; i < lines.Count; ++i) {
            var t = lines[i].Trim();
            if (!t.StartsWith("[")) continue;
            if (from >= 0) { to = i; return true; }
            var end = t.IndexOf(']');
            if (end > 0 && string.Equals(t.Substring(1, end - 1).Trim(), name, StringComparison.OrdinalIgnoreCase)) from = i + 1;
        }
        to = lines.Count; return from >= 0;
    }
    int Find(string section, string key) {
        int from, to; if (!Section(section, out from, out to)) return -1;
        for (int i = from; i < to; ++i) {
            var t = lines[i]; var eq = t.IndexOf('=');
            if (eq > 0 && string.Equals(t.Substring(0, eq).Trim(), key, StringComparison.OrdinalIgnoreCase)) return i;
        }
        return -1;
    }
    public string Get(string section, string key) {
        var i = Find(section, key); return i < 0 ? null : lines[i].Substring(lines[i].IndexOf('=') + 1).Trim();
    }
    public void Set(string section, string key, string value) {
        value = value.Replace("\r", " ").Replace("\n", " ");
        var i = Find(section, key); var cr = eol == "\r\n" ? "\r" : "";
        if (i >= 0) {
            var had = lines[i].EndsWith("\r") ? "\r" : "";
            lines[i] = lines[i].Substring(0, lines[i].IndexOf('=')).TrimEnd() + " = " + value + had; return;
        }
        int from, to;
        if (!Section(section, out from, out to)) {
            if (lines.Count > 0 && lines[lines.Count - 1].Length == 0) lines.RemoveAt(lines.Count - 1);
            else if (lines.Count > 0) lines[lines.Count - 1] = lines[lines.Count - 1].TrimEnd('\r') + cr;
            lines.Add(cr); lines.Add("[" + section + "]" + cr); lines.Add(key + " = " + value + cr); lines.Add(""); return;
        }
        // After the last key: comments below it may belong to the next section.
        while (to > from && (lines[to - 1].Trim().Length == 0 || lines[to - 1].TrimStart().StartsWith(";"))) --to;
        if (to == lines.Count) { lines[to - 1] = lines[to - 1].TrimEnd('\r') + cr; lines.Add(key + " = " + value); }
        else lines.Insert(to, key + " = " + value + cr);
    }
    // The mod reads the name in the PC's own code page.
    public static string FromScreen(string s) { return Bytes.GetString(Encoding.Default.GetBytes(s)); }
    public static string ToScreen(string s) { return Encoding.Default.GetString(Bytes.GetBytes(s)); }
}

public sealed class Fault : Exception { public Fault(string what) : base(what) { } }

public sealed class Mod {
    public readonly Pc Pc; public readonly string Game;
    public Mod(Pc pc, string game) { Pc = pc; Game = game; }
    string G(string f) { return Path.Combine(Game, f); }
    string K(string f) { return Path.Combine(Pc.Kit, f); }
    public string IniPath { get { return G("aimp.ini"); } }
    public bool Installed { get { return File.Exists(G("xinput1_3.dll")) && File.Exists(IniPath); } }
    public bool KitComplete { get { return File.Exists(K("xinput1_3.dll")) && File.Exists(K("aimp.ini")) && !Same(Pc.Kit, Game); } }
    static bool Same(string a, string b) {
        return string.Equals(Path.GetFullPath(a).TrimEnd('\\'), Path.GetFullPath(b).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);
    }

    // The version is in the DLL as "0.10.27 (<build day and time>)".
    public static string VersionOf(string dll) {
        try {
            var m = Regex.Match(File.ReadAllText(dll, Ini.Bytes), @"(?<![\d.])(\d+\.\d+\.\d+) \([A-Z][a-z]{2} [ \d]\d \d{4} \d\d:\d\d:\d\d\)");
            return m.Success ? m.Groups[1].Value : null;
        } catch { return null; }
    }
    public string InstalledVersion { get { return VersionOf(G("xinput1_3.dll")); } }
    public string KitVersion { get { return VersionOf(K("xinput1_3.dll")); } }

    // The one AI.exe the mod is made for (core/twin.cpp: time stamp and image size).
    public static bool RightGame(string exe) {
        try {
            using (var f = new BinaryReader(new FileStream(exe, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))) {
                f.BaseStream.Position = 0x3C; var pe = f.ReadInt32();
                f.BaseStream.Position = pe; if (f.ReadUInt32() != 0x4550) return false;
                f.BaseStream.Position = pe + 8; if (f.ReadUInt32() != 0x54E3199D) return false;
                f.BaseStream.Position = pe + 24 + 56; return f.ReadUInt32() == 0x01F81000;
            }
        } catch { return false; }
    }

    // One line for the player: what is installed, and what does not fit. Null = all is well.
    public string VersionLine() {
        var v = InstalledVersion;
        return Installed ? "Version " + (v ?? "unknown") + " is installed" : "The mod is not installed yet";
    }
    public bool Outdated { get { return Installed && KitComplete && KitVersion != null && KitVersion != InstalledVersion; } }
    public string Warning() {
        if (!RightGame(G("AI.exe"))) return "These game files are not the Steam version the mod is made for. In Steam, open the game's Properties, Installed Files, and verify them.";
        if (!Installed) return null;
        if (!File.Exists(Pc.SystemXInput)) return "Windows has no xinput1_3.dll. Install the DirectX End-User Runtime, or the game will not start with the mod.";
        var ini = Ini.Load(IniPath);
        if (ini.Get("general", "enabled") == "0") return "The mod is switched off in aimp.ini (enabled = 0).";
        var here = InstalledVersion; var kit = KitComplete ? KitVersion : null;
        if (Outdated) return "This folder holds version " + kit + ". Press Update under \"Install and help\". Both of you need the same version.";
        var stamp = Regex.Match(ini.Text, @"(?m)^; build v([\d.]+)");
        if (here != null && stamp.Success && stamp.Groups[1].Value != here)
            return "The mod is version " + here + ", its settings are from " + stamp.Groups[1].Value + ". Press Repair under \"Install and help\".";
        if (CanPrepare && !File.Exists(MadeBy)) return "Your friend's character model is not finished. Press Repair under \"Install and help\".";
        return null;
    }

    void Closed() { if (Pc.Running(Game)) throw new Fault("Close Alien: Isolation first, then try again."); }
    void Need() { if (!Installed) throw new Fault("The mod is not installed yet. Press Install first."); }

    // --- Together (auto), Play alone (off): the same lines SetMode.ps1 writes --------------------------------------------------------------
    public static readonly Regex SharedSave = new Regex(@"^\d{8}-\d{6}_[A-Z0-9_]+_(station|checkpoint|join)_(host|friend)\.ais$");
    public string NewestShared() {
        // Without HostShared.bat this is a kit whose mod does not know "checkpoint = shared".
        if (!File.Exists(K("HostShared.bat"))) return null;
        try {
            return Directory.GetFiles(G(@"aimp-share\saves"), "*.ais").Select(Path.GetFileName).Where(n => SharedSave.IsMatch(n))
                .OrderBy(n => n, StringComparer.Ordinal).LastOrDefault();
        } catch { return null; }
    }
    public static DateTime? SharedTime(string name) {
        DateTime t;
        return DateTime.TryParseExact(name.Substring(0, 15), "yyyyMMdd-HHmmss", null, System.Globalization.DateTimeStyles.None, out t) ? t : (DateTime?)null;
    }
    // checkpoint: null = leave it, else auto | MSSVnn | shared.
    public void SetMode(string mode, string checkpoint) {
        Need(); Closed();
        if (checkpoint == "shared" && NewestShared() == null) throw new Fault("There is no save of a game together on this PC yet.");
        var ini = Ini.Load(IniPath);
        if (checkpoint != null) ini.Set("net", "checkpoint", checkpoint);
        else if (ini.Get("net", "checkpoint") == "shared") ini.Set("net", "checkpoint", "auto");
        var on = mode != "off";
        ini.Set("net", "mode", mode); ini.Set("net", "multiplayer_alpha", on ? "1" : "0");
        if (on) { ini.Set("net", "transport", "steam"); ini.Set("net", "peer_steamid", "0"); }
        var hosts = mode == "host" || mode == "auto"; ini.Set("lobby", "enabled", hosts ? "1" : "0");
        if (hosts) { ini.Set("lobby", "type", "friends"); ini.Set("lobby", "max_members", "2"); }
        ini.Set("ownership", "mode", "window"); ini.Set("ownership", "yaw_gate", "1");
        ini.Save(IniPath);
    }
    public void NewestSave() { Need(); Closed(); var ini = Ini.Load(IniPath); ini.Set("net", "checkpoint", "auto"); ini.Save(IniPath); }
    public string Mode { get { return Installed ? Ini.Load(IniPath).Get("net", "mode") ?? "off" : null; } }
    public string Checkpoint { get { return Installed ? Ini.Load(IniPath).Get("net", "checkpoint") ?? "auto" : "auto"; } }
    // The missions to offer: those with a save, without the ones aimp.ini still excludes.
    public List<int> Missions() {
        var all = Steam.Missions(Pc);
        try { if (Installed && Regex.IsMatch(Ini.Load(IniPath).Text, @"except the LV-426\s*(\r?\n;)?\s*flashbacks")) all.Remove(9); } catch { }
        return all;
    }

    // --- options the player changed here: kept apart, so that an update can put them back into the new aimp.ini --------------------
    string OwnPath { get { return G("aimp-launcher.txt"); } }
    public void SetOption(string section, string key, string value) {
        Need(); Closed();
        var ini = Ini.Load(IniPath); if (ini.Get(section, key) == value) return;
        ini.Set(section, key, value); ini.Save(IniPath);
        var own = Own(); own[section + "." + key] = value;
        File.WriteAllLines(OwnPath, own.Select(p => p.Key + "=" + p.Value).ToArray(), Ini.Bytes);
    }
    public Dictionary<string, string> Own() {
        var d = new Dictionary<string, string>();
        if (File.Exists(OwnPath)) foreach (var l in File.ReadAllLines(OwnPath, Ini.Bytes)) {
            var e = l.IndexOf('='); if (e > 0 && l.IndexOf('.') > 0 && l.IndexOf('.') < e) d[l.Substring(0, e)] = l.Substring(e + 1);
        }
        return d;
    }

    // --- Install / Repair / Uninstall: what Install.ps1 and Uninstall.ps1 do -------------------------------------------------------
    public void Install() {
        if (!KitComplete) throw new Fault("The mod's files are not beside this window. Unpack the whole zip into a folder of its own and start it from there.");
        Closed();
        if (!File.Exists(Pc.SystemXInput)) throw new Fault("Windows has no xinput1_3.dll. Install the DirectX End-User Runtime, then try again.");
        var dll = G("xinput1_3.dll");
        if (File.Exists(dll) && !File.Exists(IniPath)) throw new Fault("There is already an xinput1_3.dll in the game's folder that is not ours, probably another mod. Move it away first.");
        try {
            File.Copy(K("xinput1_3.dll"), dll, true);
            var fresh = Ini.Load(K("aimp.ini"));
            if (File.Exists(IniPath)) {
                var old = Ini.Load(IniPath); var name = old.Get("general", "name");
                if (!string.IsNullOrEmpty(name)) fresh.Set("general", "name", name);
                foreach (var p in Own()) {
                    var dot = p.Key.IndexOf('.'); string s = p.Key.Substring(0, dot), k = p.Key.Substring(dot + 1);
                    if (fresh.Get(s, k) != null) fresh.Set(s, k, p.Value);
                }
            }
            fresh.Save(IniPath);
        } catch (UnauthorizedAccessException) { throw new Fault("Windows did not let the files be written. Is the game still open?"); }
        catch (IOException e) { throw new Fault("The files could not be copied: " + e.Message); }
    }
    public bool CanPrepare { get { return File.Exists(K("prepare-levels.exe")); } }
    public bool ModelsMissing { get {
        try { return !Directory.Exists(G("aimp-packages")) || Directory.GetFiles(G("aimp-packages"), "package.txt", SearchOption.AllDirectories).Length == 0 ||
            CanPrepare && (!File.Exists(MadeBy) || File.ReadAllText(MadeBy).Trim() != ToolMark()); } catch { return true; } } }
    // Which tool made the models: a newer one adds to them (0.10.39: the space suit), so an update makes them once more. Install.ps1 writes the same file.
    string MadeBy { get { return G(@"aimp-packages\made-by.txt"); } }
    string ToolMark() { using (var h = System.Security.Cryptography.SHA256.Create()) using (var f = File.OpenRead(K("prepare-levels.exe"))) return BitConverter.ToString(h.ComputeHash(f)).Replace("-", ""); }
    // The other player's body, made from this PC's own game. False = not every level could be done.
    public bool Prepare(Action<string> say) {
        var free = new DriveInfo(Path.GetPathRoot(Path.GetFullPath(Game))).AvailableFreeSpace;
        if (free < 1610612736L) throw new Fault("The mod is installed, but your friend's character model needs 1.5 GB free on the game's drive while it is made. Make room, then press Repair.");
        var i = new ProcessStartInfo(K("prepare-levels.exe"), "prepare \"" + Game + "\" \"" + G("aimp-packages") + "\"") {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        using (var p = new Process { StartInfo = i }) {
            p.OutputDataReceived += (o, e) => { if (!string.IsNullOrEmpty(e.Data)) say(e.Data); };
            p.ErrorDataReceived += (o, e) => { };
            p.Start(); p.BeginOutputReadLine(); p.BeginErrorReadLine(); p.WaitForExit(); if (p.ExitCode != 0) return false;
            try { File.WriteAllText(MadeBy, ToolMark()); } catch (IOException) { } catch (UnauthorizedAccessException) { }     // then they are made once more next time
            return true;
        }
    }
    static readonly string[] Files = { "aimp.ini", "aimp.ini.bak", "aimp.ini.new", "aimp.log", "aimp-crash.txt", "aimp-launcher.txt", "aimp_proxy.txt", "player.aimpmesh" };
    static readonly string[] Patterns = { "aimp.*.log", "aimp-startup*.log", "aimp-relaunch-*.log", "aimp-timeline*.log" };
    public void Uninstall() {
        Closed();
        if (File.Exists(G("xinput1_3.dll")) && !File.Exists(IniPath)) throw new Fault("The xinput1_3.dll in the game's folder is not ours. Nothing was removed.");
        try {
            // The DLL first: if it cannot go, nothing else is gone either.
            File.Delete(G("xinput1_3.dll"));
            foreach (var f in Files) File.Delete(G(f));
            foreach (var p in Patterns) foreach (var f in Directory.GetFiles(Game, p)) File.Delete(f);
            // The partner's logs, one folder for each of their games. The saves beside them stay.
            var logs = new DirectoryInfo(G(@"aimp-share\partner-logs"));
            if (logs.Exists && (logs.Attributes & FileAttributes.ReparsePoint) == 0) {
                foreach (var d in logs.GetDirectories().Where(x => (x.Attributes & FileAttributes.ReparsePoint) == 0)) { foreach (var f in d.GetFiles("aimp*")) f.Delete(); if (d.GetFileSystemInfos().Length == 0) d.Delete(); }
                if (logs.GetFileSystemInfos().Length == 0) logs.Delete(); }
            var packages = new DirectoryInfo(G("aimp-packages"));
            if (packages.Exists) { if ((packages.Attributes & FileAttributes.ReparsePoint) != 0) packages.Delete(); else packages.Delete(true); }
        } catch (UnauthorizedAccessException) { throw new Fault("Windows did not let the files be removed. Is the game still open?"); }
        catch (IOException e) { throw new Fault("Not everything could be removed: " + e.Message); }
    }
}

// One line of options.txt: section | key | kind | group | title | sentence.
public sealed class Option {
    public string Section, Key, Kind, Group, Title, Text;
    public static List<Option> Read(string text) {
        var all = new List<Option>();
        foreach (var raw in text.Replace("\r", "").Split('\n')) {
            var l = raw.Trim(); if (l.Length == 0 || l[0] == '#') continue;
            var p = l.Split('|').Select(x => x.Trim()).ToArray(); if (p.Length != 6) throw new FormatException("options.txt: " + l);
            all.Add(new Option { Section = p[0], Key = p[1], Kind = p[2], Group = p[3], Title = p[4], Text = p[5] });
        }
        return all;
    }
    public static string Embedded() {
        using (var s = new StreamReader(typeof(Option).Assembly.GetManifestResourceStream("options.txt"), Encoding.UTF8)) return s.ReadToEnd();
    }
    // Kind: "onoff" = 1/0; "pick value=label, value=label"; "number min max"; "text max".
    public string[][] Choices() {
        if (Kind == "onoff") return new[] { new[] { "1", "On" }, new[] { "0", "Off" } };
        return Kind.StartsWith("pick ") ? Kind.Substring(5).Split(';').Select(x => x.Split(new[] { '=' }, 2).Select(y => y.Trim()).ToArray()).ToArray() : null;
    }
    // What the player typed, as aimp.ini takes it; null = no.
    public string Check(string typed) {
        typed = (typed ?? "").Trim(); var k = Kind.Split(' ');
        if (k[0] == "text") return typed.Length == 0 || typed.Length > int.Parse(k[1]) || typed.IndexOfAny(new[] { '\r', '\n' }) >= 0 ? null : typed;
        if (k[0] == "number") { int n; return int.TryParse(typed, out n) && n >= int.Parse(k[1]) && n <= int.Parse(k[2]) ? n.ToString() : null; }
        return Choices().Any(c => c[0] == typed) ? typed : null;
    }
}