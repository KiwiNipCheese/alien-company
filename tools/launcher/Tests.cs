// Tests of the launcher on made-up Steam, game and mod folders. Never looks at the registry or the real game.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

public static class Tests {
    static int failed, passed; static string root;
    static void Is(bool ok, string what) { if (ok) ++passed; else { ++failed; Console.WriteLine("FAILED: " + what); } }
    static void Refused(Action a, string with, string what) { try { a(); Is(false, what + " (not refused)"); } catch (Fault f) { Is(f.Message.Contains(with), what + ": " + f.Message); } }
    static string Dir(params string[] p) { var d = Path.Combine(new[] { root }.Concat(p).ToArray()); Directory.CreateDirectory(d); return d; }

    const string Mine = "76561197960300001", Theirs = "76561197960400002", MyAccount = "34273", TheirAccount = "134274", LobbyId = "109775240000000001";
    static void Exe(string path, uint stamp) {
        var b = new byte[0x200]; b[0x3C] = 0x80; BitConverter.GetBytes(0x4550u).CopyTo(b, 0x80); BitConverter.GetBytes(stamp).CopyTo(b, 0x88);
        BitConverter.GetBytes(0x01F81000u).CopyTo(b, 0x80 + 24 + 56); File.WriteAllBytes(path, b);
    }
    static void Dll(string path, string version) { File.WriteAllText(path, "MZ\0clip 0.8.75 (old)\0" + version + " (Dec 24 2026 16:39:23), process\0", Ini.Bytes); }

    // A whole PC: Steam on one drive, the game in a second library, the kit in a folder of its own.
    static Pc Made(string name, string iniText, bool installed = true) {
        root = Path.Combine(work, name); var steam = Dir("Steam"); Dir("Steam", "steamapps"); Dir("Steam", "config");
        var library = Dir("Games, second drive"); var game = Dir("Games, second drive", "steamapps", "common", "Alien Isolation"); var kit = Dir("kit");
        File.WriteAllText(Path.Combine(steam, @"steamapps\libraryfolders.vdf"), "\"libraryfolders\"\n{\n\"0\"\n{\n\"path\"\t\t\"" + steam.Replace(@"\", @"\\") + "\"\n}\n\"1\"\n{\n\"path\"\t\t\"" + library.Replace(@"\", @"\\") + "\"\n}\n}\n");
        File.WriteAllText(Path.Combine(steam, @"config\loginusers.vdf"), "\"users\"\n{\n\"" + Mine + "\"\n{\n\"AccountName\"\t\"nostromo_kay\"\n\"PersonaName\"\t\"Käpt'n Kay\"\n}\n}\n", new UTF8Encoding(false));
        Exe(Path.Combine(game, "AI.exe"), 0x54E3199D); Dll(Path.Combine(kit, "xinput1_3.dll"), "0.10.27"); File.WriteAllText(Path.Combine(kit, "aimp.ini"), iniText, Ini.Bytes);
        File.WriteAllText(Path.Combine(root, "xinput1_3.dll"), "windows");
        var pc = new Pc { Steam = steam, Kit = kit, SystemXInput = Path.Combine(root, "xinput1_3.dll"), Desktop = Dir("Desktop"), Remembered = Path.Combine(root, @"local\game.txt"), Backups = Path.Combine(root, "Documents", "Alien Company", "Save backups"),
            UserName = "kaywinter", ComputerName = "KAYS-TOWER", ActiveAccount = uint.Parse(MyAccount), Running = g => false };
        if (installed) new Mod(pc, game).Install();
        return pc;
    }
    static string work;

    [STAThread] public static int Main(string[] args) {
        if (args.Length == 3 && args[0] == "prepare") {       // plays prepare-levels.exe
            Console.WriteLine("TECH_HUB: prepared in 1 s, 11 MB"); Directory.CreateDirectory(Path.Combine(args[2], "TECH_HUB")); File.WriteAllText(Path.Combine(args[2], @"TECH_HUB\package.txt"), "1"); return 0; }
        work = Path.GetFullPath(args[0]); if (Directory.Exists(work)) Directory.Delete(work, true); Directory.CreateDirectory(work);
        var repo = AppDomain.CurrentDomain.BaseDirectory; while (repo != null && !File.Exists(Path.Combine(repo, @"dist\aimp.ini"))) repo = Path.GetDirectoryName(repo.TrimEnd('\\'));
        var iniText = repo == null ? null : File.ReadAllText(Path.Combine(repo, @"dist\aimp.ini"), Ini.Bytes);
        if (iniText == null) { Console.WriteLine("dist\\aimp.ini not found above the build folder"); return 2; }

        IniFile(iniText); Finding(iniText); Installing(iniText); Modes(iniText); Reports(iniText); TheSaves(iniText); TheWindow(iniText, args.Length > 1 ? args[1] : "");
        Console.WriteLine(passed + " checks passed, " + failed + " failed"); return failed == 0 ? 0 : 1;
    }

    static void IniFile(string text) {
        var ini = new Ini(text); Is(ini.Text == text, "an unchanged ini is byte for byte the same");
        Is(ini.Get("net", "checkpoint") == "auto" && ini.Get("NET", "Mode") == "auto", "values are read");
        ini.Set("net", "checkpoint", "MSSV04"); ini.Set("spawn", "alien", "1");
        var a = text.Split('\n'); var b = ini.Text.Split('\n'); Is(a.Length == b.Length, "no line comes or goes");
        Is(Enumerable.Range(0, a.Length).Count(i => a[i] != b[i]) == 2, "only the two lines change");
        Is(a.Where(l => l.StartsWith(";")).SequenceEqual(b.Where(l => l.StartsWith(";"))), "all comments stay");
        ini = new Ini("[a]\r\nx = 1\r\n\r\n; about b\r\n[b]\r\ny=2"); ini.Set("a", "z", "3"); ini.Set("b", "w", "4"); ini.Set("c", "v", "5"); ini.Set("b", "y", "9");
        Is(ini.Text.Contains("; about b\r\n[b]\r\ny = 9\r\nw = 4\r\n") && ini.Get("a", "z") == "3" && ini.Get("c", "v") == "5" && !ini.Text.Replace("\r\n", "").Contains("\n"), "new keys and sections, whole line ends: " + ini.Text);
        ini = new Ini("[a]\nx=1\n;x=5\nx=2\n"); ini.Set("a", "x", "7"); Is(ini.Text == "[a]\nx = 7\n;x=5\nx=2\n", "the first key counts, comments are not keys");
        var o = Option.Read(Option.Embedded()); Is(o.Count > 15, "options.txt is read");
        var own = new Ini(text); foreach (var x in o) { var v = own.Get(x.Section, x.Key); if (v != null && x.Section + x.Key != "generalname") Is(x.Check(v) != null, "options.txt takes today's " + x.Key + " = " + v); }
        Is(o.Select(x => x.Section + x.Key).Distinct().Count() == o.Count, "no option twice");
        Console.WriteLine("options not in this aimp.ini: " + string.Join(", ", o.Where(x => own.Get(x.Section, x.Key) == null).Select(x => x.Key)));
    }

    static void Finding(string text) {
        var pc = Made("finding", text); var game = Steam.FindGame(pc);
        Is(game != null && game.Contains("second drive"), "the game is found in the second library");
        File.Delete(Path.Combine(game, "AI.exe")); Is(Steam.FindGame(pc) == null, "no AI.exe, no game");
        var by = Dir("by hand"); Exe(Path.Combine(by, "AI.exe"), 0x54E3199D); Steam.Remember(pc, by); Is(Steam.FindGame(pc) == by, "the chosen folder is remembered");
        pc.Steam = null; Is(Steam.FindGame(pc) == by, "also without Steam"); File.Delete(pc.Remembered); Is(Steam.FindGame(pc) == null && Steam.Missions(pc).Count == 0, "no Steam at all");
        Exe(Path.Combine(by, "AI.exe"), 1); Is(!Mod.RightGame(Path.Combine(by, "AI.exe")), "another AI.exe is noticed");
        Is(new Mod(pc, by).Warning().Contains("not the Steam version"), "and said");
    }

    static void Installing(string text) {
        var pc = Made("installing", text, false); var game = Steam.FindGame(pc); var m = new Mod(pc, game);
        Is(!m.Installed && m.Warning() == null, "not installed yet");
        Refused(() => m.SetMode("host", "auto"), "not installed", "Host before Install");
        File.WriteAllText(Path.Combine(game, "xinput1_3.dll"), "another mod"); Refused(m.Install, "not ours", "another mod's DLL"); Refused(m.Uninstall, "not ours", "uninstall leaves another mod's DLL");
        Is(File.ReadAllText(Path.Combine(game, "xinput1_3.dll")) == "another mod", "and it is untouched"); File.Delete(Path.Combine(game, "xinput1_3.dll"));
        pc.Running = g => true; Refused(m.Install, "Close Alien", "install with the game open"); pc.Running = g => false;
        m.Install(); Is(m.Installed && m.InstalledVersion == "0.10.27", "installed, version " + m.InstalledVersion);
        // An update: the player's name and the options changed in the launcher stay, everything else is new.
        m.SetOption("spawn", "alien", "1"); m.SetOption("general", "name", Ini.FromScreen("Käthe")); Is(File.Exists(m.IniPath + ".bak"), "a backup is kept");
        var old = Ini.Load(m.IniPath); old.Set("net", "copy_drive", "input"); old.Save(m.IniPath);
        Dll(Path.Combine(pc.Kit, "xinput1_3.dll"), "0.10.28"); Is((m.Warning() ?? "").Contains("0.10.28"), "an older version in the game is said: " + m.Warning());
        m.Install(); var now = Ini.Load(m.IniPath);
        Is(now.Get("spawn", "alien") == "1" && Ini.ToScreen(now.Get("general", "name")) == "Käthe" && now.Get("net", "copy_drive") == "position", "repair keeps the player's own choices only");
        Is(m.InstalledVersion == "0.10.28", "updated");
        var stamp = new Ini("; build v0.10.20\r\n" + now.Text); stamp.Save(m.IniPath); Is((m.Warning() ?? "").Contains("settings are from 0.10.20"), "an old aimp.ini is said: " + m.Warning());
        File.Copy(System.Reflection.Assembly.GetExecutingAssembly().Location, Path.Combine(pc.Kit, "prepare-levels.exe"));
        var said = new List<string>(); Is(m.ModelsMissing && m.Prepare(said.Add) && !m.ModelsMissing && said.Count == 1, "the character model step runs");
        var made = Path.Combine(game, @"aimp-packages\made-by.txt"); File.Delete(made); Is(m.ModelsMissing, "models of an older version are made once more");
        Is(m.Prepare(said.Add) && !m.ModelsMissing, "and then never again"); using (var f = new FileStream(Path.Combine(pc.Kit, "prepare-levels.exe"), FileMode.Append)) f.WriteByte(0);
        Is(m.ModelsMissing, "a newer tool makes them once more");
        m.Install(); Is(m.Prepare(said.Add) && !(m.Warning() ?? "").Contains("not finished"), "finished models: nothing to say"); File.Delete(made); var same = Ini.Load(m.IniPath); new Ini(Regex.Replace(same.Text, @"(?m)^; build v[\d.]+", "; build v0.10.28")).Save(m.IniPath); Is((m.Warning() ?? "").Contains("not finished"), "a model that was not finished is said: " + m.Warning());
        foreach (var f in new[] { "aimp.log", "aimp.3.log", "aimp-crash.txt", "aimp-startup.log", "readme.txt" }) File.WriteAllText(Path.Combine(game, f), "x");
        Directory.CreateDirectory(Path.Combine(game, @"aimp-share\saves")); Directory.CreateDirectory(Path.Combine(game, "DATA")); Directory.CreateDirectory(Path.Combine(game, @"aimp-share\partner-logs\20261224-161201")); File.WriteAllText(Path.Combine(game, @"aimp-share\partner-logs\20261224-161201\aimp.log"), "x"); File.WriteAllText(Path.Combine(game, @"aimp-share\saves\a.ais"), "x");
        m.Uninstall(); var left = string.Join(",", Directory.GetFileSystemEntries(game).Select(Path.GetFileName).OrderBy(x => x, StringComparer.Ordinal));
        Is(left == "AI.exe,DATA,aimp-share,readme.txt", "uninstall leaves the game, the shared saves and other people's files: " + left); Is(!Directory.Exists(Path.Combine(game, @"aimp-share\partner-logs")) && File.Exists(Path.Combine(game, @"aimp-share\saves\a.ais")), "the partner's logs go, the saves stay");
        pc.Kit = game; Refused(m.Install, "Unpack", "started from the game's folder");
    }

    static void Modes(string text) {
        var pc = Made("modes", text); var game = Steam.FindGame(pc); var m = new Mod(pc, game);
        Is(m.Missions().Count == 0, "no mission saves");
        var remote = Dir("Steam", "userdata", MyAccount, "214490", "remote"); foreach (var n in new[] { 1, 2, 4, 9, 18 }) File.WriteAllText(Path.Combine(remote, "MSSV" + n.ToString("00") + ".ais"), "");
        var other = Dir("Steam", "userdata", TheirAccount, "214490", "remote"); File.WriteAllText(Path.Combine(other, "MSSV07.ais"), "");
        Is(Steam.Missions(pc).SequenceEqual(new[] { 1, 2, 4, 9, 18 }), "this account's missions, not another's");
        Is(m.Missions().Contains(9) == !text.Contains("except the LV-426"), "mission 9 as aimp.ini has it");
        pc.ActiveAccount = 0; File.SetLastWriteTimeUtc(Path.Combine(other, "MSSV07.ais"), DateTime.UtcNow.AddHours(1)); Is(Steam.Missions(pc).SequenceEqual(new[] { 7 }), "Steam closed: the account that saved last");
        m.SetMode("host", "MSSV04"); var i = Ini.Load(m.IniPath);
        Is(i.Get("net", "mode") == "host" && i.Get("net", "multiplayer_alpha") == "1" && i.Get("lobby", "enabled") == "1" && i.Get("net", "checkpoint") == "MSSV04" && i.Get("lobby", "type") == "friends", "Host at mission 4");
        m.SetMode("auto", "MSSV04"); i = Ini.Load(m.IniPath);
        Is(i.Get("net", "mode") == "auto" && i.Get("net", "multiplayer_alpha") == "1" && i.Get("lobby", "enabled") == "1" && i.Get("lobby", "type") == "friends" && i.Get("net", "peer_steamid") == "0" && i.Get("net", "checkpoint") == "MSSV04", "Play together at mission 4");
        m.SetMode("client", null); i = Ini.Load(m.IniPath); Is(i.Get("net", "mode") == "client" && i.Get("lobby", "enabled") == "0" && i.Get("net", "checkpoint") == "MSSV04", "Join leaves the mission");
        m.SetMode("off", null); i = Ini.Load(m.IniPath); Is(i.Get("net", "mode") == "off" && i.Get("net", "multiplayer_alpha") == "0" && i.Get("lobby", "enabled") == "0", "Play alone");
        // Go on from a shared save
        Is(m.NewestShared() == null, "nothing together yet"); Refused(() => m.SetMode("host", "shared"), "no save", "continue without a save");
        var saves = Dir("Games, second drive", "steamapps", "common", "Alien Isolation", "aimp-share", "saves");
        foreach (var n in new[] { "20261220-200000_TECH_HUB_station_host.ais", "20261223-231500_SCI_HUB_join_friend.ais", "20261224-010000_SCI_HUB_station_host.ais.part", "20261224-020000_other.ais" }) File.WriteAllText(Path.Combine(saves, n), "x");
        Is(m.NewestShared() == null, "hidden while HostShared.bat is not in the kit"); File.WriteAllText(Path.Combine(pc.Kit, "HostShared.bat"), "");
        Is(m.NewestShared() == "20261223-231500_SCI_HUB_join_friend.ais", "the newest whole save"); Is(Mod.SharedTime(m.NewestShared()) == new DateTime(2026, 12, 23, 23, 15, 0), "and its time");
        m.SetMode("host", "shared"); Is(m.Checkpoint == "shared", "shared is set"); m.SetMode("client", null); Is(m.Checkpoint == "auto", "and taken back afterwards");
        pc.Running = g => true; Refused(() => m.SetMode("host", "auto"), "Close Alien", "mode with the game open"); Refused(() => m.SetOption("spawn", "alien", "1"), "Close Alien", "option with the game open");
    }

    static byte[] Save(int seed) { var b = new byte[Saves.SlotSize]; new Random(seed).NextBytes(b); return b; }
    static void TheSaves(string text) {
        var pc = Made("saves", text); var game = Steam.FindGame(pc); var m = new Mod(pc, game); var s = new Saves(pc, m); var now = new DateTime(2026, 12, 30, 20, 0, 0); pc.Now = () => now;
        Is(s.Backup() == null && s.List().Count == 0, "no saves: nothing to copy, nothing to list");
        var remote = Dir("Steam", "userdata", MyAccount, "214490", "remote"); Func<string, string> at = n => Path.Combine(remote, n); Func<string, byte[]> read = n => File.ReadAllBytes(at(n));
        Is(s.Backup() == null, "an empty folder: nothing to copy");
        File.WriteAllBytes(at("CHSV00.ais"), Save(1)); File.WriteAllBytes(at("CHSV01.ais"), Save(2)); File.WriteAllText(at("MSSV01.ais"), "m1"); File.WriteAllText(at("PROGRESSION.ais"), "p1"); File.WriteAllText(at("input.cfg"), "keys");
        File.SetLastWriteTime(at("CHSV01.ais"), new DateTime(2026, 10, 1, 22, 50, 0)); File.SetLastWriteTime(at("CHSV00.ais"), new DateTime(2026, 9, 8, 7, 50, 0));
        pc.Running = g => true; Is(s.Backup() == null, "not while the game is open"); pc.Running = g => false;
        var first = s.Backup(); Is(first != null && first.StartsWith(pc.Backups) && Directory.GetFiles(first).Length == 5 && !File.Exists(Path.Combine(first, "input.cfg")), "the first copy: the saves and nothing else");
        Is(File.ReadAllBytes(Path.Combine(first, "CHSV01.ais")).SequenceEqual(Save(2)), "byte for byte"); now = now.AddMinutes(1); Is(s.Backup() == null, "the same saves are not copied twice");
        Is(s.List().Count == 1 && s.List()[0].Text.Contains("always kept") && s.List()[0].Text.Contains("1 October 2026, 22:50"), "listed: " + s.List()[0].Text);
        // A new game together wrote over the campaign: back to the first copy.
        File.WriteAllBytes(at("CHSV00.ais"), Save(3)); File.WriteAllBytes(at("CHSV01.ais"), Save(4)); File.WriteAllText(at("PROGRESSION.ais"), "p2"); File.WriteAllText(at("MSSV02.ais"), "m2");
        s.Use(s.List().Last()); Is(read("CHSV00.ais").SequenceEqual(Save(1)) && read("CHSV01.ais").SequenceEqual(Save(2)) && File.ReadAllText(at("PROGRESSION.ais")) == "p1", "the old campaign is back");
        Is(File.ReadAllText(at("MSSV02.ais")) == "m2" && File.ReadAllText(at("input.cfg")) == "keys", "what the copy does not know stays"); Is(s.List().Count == 2, "what was there before is a copy now");
        s.Use(s.List()[0]); Is(read("CHSV00.ais").SequenceEqual(Save(3)) && File.ReadAllText(at("PROGRESSION.ais")) == "p2", "and back again");
        // A save of a game together.
        var together = Dir("Games, second drive", "steamapps", "common", "Alien Isolation", "aimp-share", "saves"); var one = Path.Combine(together, "20261230-231500_SCI_HUB_station_friend.ais"); File.WriteAllBytes(one, Save(9));
        File.WriteAllText(Path.Combine(together, "20261230-231600_SCI_HUB_station_friend.ais"), "half"); File.WriteAllText(Path.Combine(together, "other.ais"), "x");
        var e = s.List()[0]; Is(!e.Set && e.Title == "Together, 30 December, 23:15" && e.Text == "Scimed Tower. Saved at a save station; your friend was the host.", "a save together: " + e.Title + " / " + e.Text);
        Is(s.List().Count(x => !x.Set) == 1, "halves and strangers are not listed"); s.Use(e); Is(read("CHSV00.ais").SequenceEqual(Save(9)) && read("CHSV01.ais").SequenceEqual(Save(9)) && File.ReadAllText(at("MSSV01.ais")) == "m1" && File.ReadAllText(at("PROGRESSION.ais")) == "p2", "it is in both slots, the rest stays");
        // Refusals change nothing.
        var was = read("CHSV00.ais"); File.WriteAllBytes(one, new byte[Saves.SlotSize]); Refused(() => s.Use(e), "damaged", "an empty save"); File.Delete(one); Refused(() => s.Use(e), "not there any more", "a save that is gone");
        var copy = s.List().First(x => x.Set); File.WriteAllText(Path.Combine(copy.Path, "MSSV01.ais"), "changed"); Refused(() => s.Use(copy), "damaged", "a changed copy"); File.Delete(Path.Combine(copy.Path, "MSSV01.ais")); Refused(() => s.Use(copy), "not complete", "a copy with a file missing");
        pc.Running = g => true; Refused(() => s.Use(s.List().Last()), "Close Alien", "with the game open"); pc.Running = g => false; Is(read("CHSV00.ais").SequenceEqual(was), "and nothing was changed");
        // One file cannot be written: all of them are as they were.
        var before = Directory.GetFiles(remote).ToDictionary(f => f, File.ReadAllBytes); File.SetAttributes(at("PROGRESSION.ais"), FileAttributes.ReadOnly); Refused(() => s.Use(s.List().Last()), "as they were", "a file that cannot be written"); File.SetAttributes(at("PROGRESSION.ais"), FileAttributes.Normal);
        Is(before.All(b => File.ReadAllBytes(b.Key).SequenceEqual(b.Value)), "half a change is taken back");
        // The first copy stays, of the others the newest twenty; another account has its own.
        for (int i = 0; i < 25; ++i) { now = now.AddMinutes(1); File.WriteAllText(at("PROGRESSION.ais"), "n" + i); Is(s.Backup() != null, "copy " + i); }
        var sets = s.List().Where(x => x.Set).ToList(); Is(sets.Count == Saves.Keep + 1 && sets.Last().Path == first, "the first and the newest twenty: " + sets.Count);
        var other = Dir("Steam", "userdata", TheirAccount, "214490", "remote"); File.WriteAllBytes(Path.Combine(other, "CHSV00.ais"), Save(7)); pc.ActiveAccount = uint.Parse(TheirAccount); Is(s.List().Count == 0 && s.Backup() != null && s.List().Count == 1, "another account does not see them");
        pc.Backups = null; Is(s.Backup() == null && s.Home == null, "no documents folder: no copies, no fault");
    }

    static void Reports(string text) {
        var pc = Made("reports", text); var game = Steam.FindGame(pc); var m = new Mod(pc, game); string note;
        m.SetOption("general", "name", "Kay the Brave");
        var log = "=== Alien: Isolation Multiplayer -- session ===\r\n" +
            "config: enabled=1 mode=host peer=0 name=Kay the Brave rate=40Hz\r\n" +
            "file digest: hashed C:\\Users\\kaywinter\\Games\\AI.exe\r\n{\"path\":\"C:\\\\Users\\\\kaywinter\\\\x\"} KAYS-TOWER kaywinter nostromo_kay\r\n" +
            "session active: self=" + Mine + " peers=1\r\npeer " + Theirs + " said hello: 'Zed O'Neil'\r\nplayer Zed O'Neil is down\r\n" +
            "lobby " + LobbyId + " host " + Mine + " hex 01100001000085E1 [U:1:" + TheirAccount + "] STEAM_0:0:67137 userdata\\" + TheirAccount + "\\214490 udp=127.0.0.1:27150 relay 93.184.216.34:27015\r\n" +
            "hostNonce=123456789012345678 generation=9 v0.10.27\r\n";
        File.WriteAllBytes(Path.Combine(game, "aimp.log"), Ini.Bytes.GetBytes(log).Concat(Encoding.UTF8.GetBytes("friend Käpt'n Kay\r\n")).Concat(Encoding.Default.GetBytes("again Käpt'n Kay\r\n")).ToArray());
        File.WriteAllText(Path.Combine(game, "aimp-crash.txt"), "crash in C:\\Users\\kaywinter\\AppData\\Local\\x.dll+123");
        var p = Dir("Games, second drive", "steamapps", "common", "Alien Isolation", "aimp-share", "partner-logs", "20261224-161201");
        File.WriteAllText(Path.Combine(p, "aimp.log"), "config: enabled=1 mode=client peer=0 name=Zed O'Neil rate=40Hz\r\nD:\\Users\\zorro77\\Steam zorro77\r\nsession active: self=" + Theirs + " peers=1\r\npeer " + Mine + " said hello: 'Kay the Brave'\r\n");
        File.WriteAllText(Path.Combine(p, "aimp-startup.log"), "peer " + Mine + " D:\\Users\\zorro77\\y\r\n");
        var saves = Dir("Games, second drive", "steamapps", "common", "Alien Isolation", "aimp-share", "saves");
        File.WriteAllText(Path.Combine(saves, "20261220-200000_TECH_HUB_station_host.ais"), "clean save"); File.WriteAllBytes(Path.Combine(saves, "20261221-200000_TECH_HUB_station_host.ais"), new byte[5].Concat(BitConverter.GetBytes(long.Parse(Mine))).ToArray());

        var zip = Report.Make(pc, game, false, out note); var all = Read(zip);
        Is(Path.GetDirectoryName(zip) == pc.Desktop, "on the desktop"); Is(!all.Keys.Any(k => k.EndsWith(".ais")), "no saves unless ticked");
        foreach (var f in new[] { "aimp.log", "aimp-crash.txt", "aimp.ini", "version.txt", "partner-logs/20261224-161201/aimp.log", "partner-logs/20261224-161201/aimp-startup.log" }) Is(all.ContainsKey(f), "in the zip: " + f);
        var everything = string.Join("\n", all.Values);
        foreach (var s in new[] { Mine, Theirs, LobbyId, "kaywinter", "nostromo_", "KAYS-TOWER", "Kay the Brave", "Zed O", "zorro77", "pt'n Kay", "85E1", TheirAccount, "67137", "93.184" })
            Is(everything.IndexOf(s, StringComparison.OrdinalIgnoreCase) < 0, "still in the report: " + s);
        var my = all["aimp.log"]; var his = all["partner-logs/20261224-161201/aimp.log"];
        Is(my.Contains("self=PLAYER-1-ID") && my.Contains("peer PLAYER-2-ID said hello: 'PLAYER-2'") && my.Contains("player PLAYER-2 is down") && my.Contains("name=PLAYER-1 rate="), "both players can be told apart:\n" + my);
        Is(his.Contains("self=PLAYER-2-ID") && his.Contains("peer PLAYER-1-ID said hello: 'PLAYER-1'") && his.Contains(@"D:\Users\PLAYER-2\Steam PLAYER-2"), "the same names in the partner's log:\n" + his);
        Is(all["partner-logs/20261224-161201/aimp-startup.log"].Contains(@"Users\PLAYER-2\y"), "a short partner's log belongs to the partner");
        Is(my.Contains("hostNonce=123456789012345678 generation=9 v0.10.27") && my.Contains("127.0.0.1:27150"), "other numbers stay");
        Is(all["aimp.ini"].Contains("name = PLAYER-1") && all["aimp.ini"].Contains("; Shown to the other player."), "aimp.ini with its comments"); Is(all["version.txt"].Contains("mod installed: 0.10.27"), "the version");
        // A crash record prints memory word by word: ids in two halves, pieces of names, and the game's folder with a name in it.
        uint mine = (uint)(long.Parse(Mine) - Steam.IdBase), theirs = (uint)(long.Parse(Theirs) - Steam.IdBase), stranger = 0x1A2B3C4D;
        File.WriteAllText(Path.Combine(game, "aimp-crash.txt"), "game: D:\\Jane Smith\\SteamLibrary\\steamapps\\common\\Alien Isolation\\AI.exe\r\nand E:/Jane Smith/Alien Isolation/x {\"p\":\"D:\\\\Jane Smith\\\\Lib\\\\steamapps\\\\common\"}\r\nregisters\r\n" +
            "  eax " + theirs.ToString("X8") + "\r\n  ebx 00000001\r\n  ecx 0F00BA10  -> AI.exe+00EF5D80\r\n  edx 01100001\r\nmemory at esp\r\n  +000 " + mine.ToString("X8") + "\r\n  +004 01100001\r\n  +008 " + stranger.ToString("X8") + "\r\n  +00C 01100001\r\n" +
            "  +010 656E614A\r\n  +014 0061004A\r\n  +018 00656E61\r\n  +01C 00000014\r\n  +020 5C9EF010\r\n  +024 6E616A20  AI.exe+0025FB9D\r\n");
        var crash = Read(Report.Make(pc, game, false, out note))["aimp-crash.txt"];
        foreach (var s in new[] { "Jane", mine.ToString("X8"), theirs.ToString("X8"), "1A2B3C4D", "656E614A", "0061004A", "00656E61" }) Is(crash.IndexOf(s, StringComparison.OrdinalIgnoreCase) < 0, "still in the crash record: " + s + "\n" + crash);
        foreach (var s in new[] { "GAMES\\steamapps\\common\\Alien Isolation\\AI.exe", "GAMES/Alien Isolation/x", "AI.exe+00EF5D80", "00000014", "5C9EF010", "AI.exe+0025FB9D" }) Is(crash.Contains(s), "gone from the crash record: " + s + "\n" + crash);
        // A partner's log full of strangers is left out, and named.
        var crowd = Path.Combine(p, "aimp.1.log"); File.WriteAllText(crowd, string.Join("\r\n", Enumerable.Range(0, 60).Select(i => "peer 765611979" + (61000000 + i) + " said hello: 'x" + i + "y'")));
        var without = Read(Report.Make(pc, game, false, out note)); Is(!without.Keys.Any(x => x.EndsWith("aimp.1.log")) && without["version.txt"].Contains("could not be read: partner-logs/20261224-161201/aimp.1.log"), "a crowded log is left out"); File.Delete(crowd);
        var second = Report.Make(pc, game, true, out note); Is(second != zip && File.Exists(zip), "an older report is not overwritten");
        all = Read(second); Is(all.ContainsKey("saves/20261220-200000_TECH_HUB_station_host.ais") && all.Keys.Count(k => k.StartsWith("saves/")) == 1 && note.Contains("1 save was left out"), "ticked: clean saves only");
        using (new FileStream(Path.Combine(game, "aimp.log"), FileMode.Open, FileAccess.Write, FileShare.ReadWrite)) Is(Read(Report.Make(pc, game, false, out note)).ContainsKey("aimp.log"), "while the game writes its log");
        var empty = Made("no logs", text, false); Refused(() => Report.Make(empty, Steam.FindGame(empty), false, out note), "nothing to report", "no logs");
        var unpacked = Dir("unpacked"); Is(Pc.KitBeside(unpacked) == unpacked, "files beside the launcher"); var inner = Dir("unpacked", "files"); File.WriteAllText(Path.Combine(inner, "xinput1_3.dll"), "x"); Is(Pc.KitBeside(unpacked) == inner, "files in the folder files");
        // Two players who never chose a name: the word stays, the ids go.
        var c = new Cleaner(); c.OwnId(Mine); Is(c.Clean("peer " + Theirs + " said hello: 'survivor'", Cleaner.Me) == "peer PLAYER-2-ID said hello: 'survivor'", "the standard name");
        Is(c.Clean("peer " + Theirs + " said hello: 'Taylor'", Cleaner.Me) == "peer PLAYER-2-ID said hello: 'PLAYER-2'", "a player who is called like the character");
        Is(c.HoldsAnywhere("ab" + Ini.Bytes.GetString(BitConverter.GetBytes((uint)(long.Parse(Mine) - Steam.IdBase))) + "cd") && !c.HoldsAnywhere("a clean save"), "an account's number alone in a save");
        c.Name("Kay the Brave", Cleaner.Me); Is(c.HoldsAnywhere(Ini.Bytes.GetString(System.Text.Encoding.Unicode.GetBytes("xKay the Bravex"))), "a name of two bytes a letter in a save");
    }
    static Dictionary<string, string> Read(string zip) {
        using (var z = ZipFile.OpenRead(zip)) return z.Entries.ToDictionary(e => e.FullName, e => { using (var s = new StreamReader(e.Open(), Ini.Bytes)) return s.ReadToEnd(); });
    }

    static void TheWindow(string text, string pictures) {
        var pc = Made("window", text); var game = Steam.FindGame(pc); var m = new Mod(pc, game); var opened = new List<string>();
        var remote = Dir("Steam", "userdata", MyAccount, "214490", "remote"); foreach (var n in new[] { 1, 2, 3, 4, 5, 6 }) File.WriteAllText(Path.Combine(remote, "MSSV" + n.ToString("00") + ".ais"), "");
        var l = new Launcher(pc) { Open = opened.Add }; Func<string, Button> b = n => (Button)l.Window.FindName(n); var at = (ComboBox)l.Window.FindName("StartAt");
        Action<string> click = n => b(n).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Func<string, string> words = n => ((TextBlock)l.Window.FindName(n)).Text;
        Is(b("Continue").Visibility == Visibility.Collapsed, "Continue is hidden without its files"); Is(at.Items.Count == 7, "the list: newest save and six missions");
        at.SelectedIndex = 4; Is(m.Mode == "auto" && words("ModeLine") == "Co-op is on", "a new install needs no choice: " + words("ModeLine")); click("Host"); Is(m.Mode == "auto" && m.Checkpoint == "MSSV04" && opened.SequenceEqual(new[] { "steam://run/214490" }), "Host sets the mission and starts Steam");
        Dir("Games, second drive", "steamapps", "common", "Alien Isolation", "aimp-share", "saves"); File.WriteAllText(Path.Combine(game, @"aimp-share\saves\20261223-231500_SCI_HUB_join_friend.ais"), "x"); File.WriteAllText(Path.Combine(pc.Kit, "HostShared.bat"), "");
        l.Refresh(); Is(b("Continue").Visibility == Visibility.Visible && words("ContinueText").Contains("23 December, 23:15"), "Continue appears: " + words("ContinueText"));
        Picture(l, pictures, "launcher-play.png");
        click("Continue"); Is(m.Checkpoint == "shared", "Continue sets shared"); click("Join"); Is(m.Mode == "auto" && opened.Count == 2, "Join starts nothing and sets nothing"); Picture(l, pictures, "launcher-join.png");
        ((Button)l.Window.FindName("AskNo")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); click("Solo"); Is(m.Mode == "off" && opened.Count == 3 && words("ModeLine").Contains("alone"), "Play alone"); click("Join"); Is(m.Mode == "auto", "Join takes Play alone back"); ((Button)l.Window.FindName("AskNo")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); click("Solo"); Is(opened.Count == 4, "alone again");
        pc.Running = g => true; click("Host"); Is(m.Mode == "off" && words("SayText").Contains("Close Alien"), "with the game open nothing changes"); pc.Running = g => false;
        // The page "Saves": the window made a copy when it opened; one click and one yes go on from a save of a game together.
        File.WriteAllBytes(Path.Combine(remote, "CHSV00.ais"), Save(1)); File.WriteAllBytes(Path.Combine(remote, "CHSV01.ais"), Save(2)); File.WriteAllBytes(Path.Combine(game, @"aimp-share\saves\20261228-011604_TECH_HUB_station_friend.ais"), Save(5)); m.SetMode("auto", "MSSV04");
        ((RadioButton)l.Window.FindName("TabSaves")).IsChecked = true; click("BackupNow"); var rows = (StackPanel)l.Window.FindName("SaveList"); Is(words("SayText") == "Your saves are copied." && rows.Children.Count == 3, "the saves page: " + words("SayText") + " " + rows.Children.Count);
        Picture(l, pictures, "launcher-saves.png"); var use = rows.Children.OfType<Border>().Select(x => ((Grid)x.Child).Children.OfType<Button>().First()).First(x => !((Saves.Entry)x.Tag).Set); use.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Is(File.ReadAllBytes(Path.Combine(remote, "CHSV00.ais")).SequenceEqual(Save(1)) && ((Grid)l.Window.FindName("Ask")).Visibility == Visibility.Visible, "it asks first"); Picture(l, pictures, "launcher-saves-ask.png"); click("AskYes");
        Is(File.ReadAllBytes(Path.Combine(remote, "CHSV00.ais")).SequenceEqual(Save(5)) && m.Checkpoint == "auto" && words("SayText").StartsWith("Done."), "the save is in place and is the one the game takes: " + words("SayText"));
        ((RadioButton)l.Window.FindName("TabOptions")).IsChecked = true; Is(((StackPanel)l.Window.FindName("OptionList")).Children.Count > 15, "the options page"); Picture(l, pictures, "launcher-options.png");
        ((RadioButton)l.Window.FindName("TabInstall")).IsChecked = true; Dll(Path.Combine(pc.Kit, "xinput1_3.dll"), "0.10.28"); l.Refresh(); Is(words("WarningText").Contains("0.10.28"), "the warning is shown"); Picture(l, pictures, "launcher-install.png");
        Is(((RadioButton)new Launcher(pc).Window.FindName("TabInstall")).IsChecked == true, "an update to do: the window opens where Update is");
        pc.Steam = null; pc.Kit = root; var none = new Launcher(pc) { Open = opened.Add }; Is(((TextBlock)none.Window.FindName("VersionLine")).Text == "The game was not found", "without a game the window still opens");
        ((Button)none.Window.FindName("Host")).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Is(opened.Count == 4, "and starts nothing"); InstallAlone(text);
    }
    // One click on Install does all of it, the model too, and asks nothing; pressed again it does not make the model again.
    static void InstallAlone(string text) {
        var pc = Made("one click", text, false); var game = Steam.FindGame(pc); File.Copy(System.Reflection.Assembly.GetExecutingAssembly().Location, Path.Combine(pc.Kit, "prepare-levels.exe"));
        var l = new Launcher(pc) { Open = a => { } }; Func<string> say = () => ((TextBlock)l.Window.FindName("SayText")).Text; var install = (Button)l.Window.FindName("Install");
        Is(((RadioButton)l.Window.FindName("TabInstall")).IsChecked == true, "not installed: the window opens where Install is");
        install.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); var until = DateTime.UtcNow.AddSeconds(30);
        while (!say().StartsWith("Installed") && DateTime.UtcNow < until) { l.Window.Dispatcher.Invoke(new Action(() => { }), System.Windows.Threading.DispatcherPriority.ApplicationIdle); System.Threading.Thread.Sleep(20); }
        var made = Path.Combine(game, @"aimp-packages\TECH_HUB\package.txt"); var m = new Mod(pc, game);
        Is(m.Installed && File.Exists(made) && !m.ModelsMissing && say().Contains("with the character model"), "one click installs the mod and the model: " + say());
        Is(((Grid)l.Window.FindName("Ask")).Visibility == Visibility.Collapsed && !((TextBlock)l.Window.FindName("WarningText")).Text.Contains("not finished"), "no question");
        File.WriteAllText(made, "kept"); install.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); Is(File.ReadAllText(made) == "kept" && say().StartsWith("Installed."), "Repair does not make a finished model again: " + say());
    }
    // Draws the window; it is open far outside the screen.
    static void Picture(Launcher l, string folder, string name) {
        if (folder.Length == 0) return; Directory.CreateDirectory(folder); const int w = 884, h = 641; const double scale = 1.5;
        var c = (FrameworkElement)l.Window.Content; var win = l.Window;
        if (!win.IsVisible) { win.WindowStartupLocation = WindowStartupLocation.Manual; win.Left = -9000; win.Top = -9000; win.ShowInTaskbar = false; win.ShowActivated = false; win.SizeToContent = SizeToContent.Manual; c.Width = w; c.Height = h; win.Show(); }
        c.UpdateLayout();
        c.Dispatcher.Invoke(new Action(() => { }), System.Windows.Threading.DispatcherPriority.ApplicationIdle);
        var v = new DrawingVisual(); using (var d = v.RenderOpen()) { d.DrawRectangle(l.Window.Background, null, new Rect(0, 0, w, h)); d.DrawRectangle(new VisualBrush(c) { Stretch = Stretch.None, ViewboxUnits = BrushMappingMode.Absolute, Viewbox = new Rect(0, 0, w, h) }, null, new Rect(0, 0, w, h)); }
        var r = new RenderTargetBitmap((int)(w * scale), (int)(h * scale), 96 * scale, 96 * scale, PixelFormats.Pbgra32); r.Render(v);
        var e = new PngBitmapEncoder(); e.Frames.Add(BitmapFrame.Create(r)); using (var f = File.Create(Path.Combine(folder, name))) e.Save(f);
    }
}