// The bug report: one zip on the desktop, without Steam ids, account names, player names, computer names and user folders. Never sent anywhere.
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

// Takes the people out of texts. Texts are Latin-1 strings: one character per byte, whatever the file's encoding is.
public sealed class Cleaner {
    readonly Dictionary<string, string> ids = new Dictionary<string, string>();        // SteamID64 -> PLAYER-n
    readonly Dictionary<string, string> lobbies = new Dictionary<string, string>();
    readonly Dictionary<string, string> names = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
    static readonly Regex Id = new Regex(@"(?<!\d)7656119\d{10}(?!\d)"), HexId = new Regex(@"(?i)1100001[0-9a-f]{8}(?![0-9a-f])"),
        Lobby = new Regex(@"(?<!\d)109775\d{12}(?!\d)"), Short = new Regex(@"STEAM_\d:([01]):(\d+)|\[?U:1:(\d+)\]?"),
        Self = new Regex(@"session active: self=(\d{17})"), Hello = new Regex(@"peer (\d{17}) said hello: '([^\r\n]*)'"),
        ConfigName = new Regex(@"(config: [^\r\n]*?\bname=)([^\r\n]*?)( rate=)"),
        Folder = new Regex(@"(?i)([\\/]+(?:Users|Documents and Settings)[\\/]+)([^\\/\r\n""'<>|:*?]+)([\\/]?)"),
        UserData = new Regex(@"(?i)([\\/]userdata[\\/]+)(\d+)"),
        Server = new Regex(@"(?<![\w:\\])\\\\([A-Za-z0-9_.-]+)(?=\\)"),
        // Where the game is installed: the folders before it can be anybody's name.
        Library = new Regex(@"(?i)(?<![\w])[A-Z]:(?:[\\/]+[^\\/\r\n""'<>|:*?]+)*?(?=[\\/]+(?:steamapps|Alien Isolation)(?:[\\/]|\b))"),
        // A crash record prints memory word by word: an id is two lines there, "+10 <account>" and "+14 01100001" (or eax and edx).
        Halves = new Regex(@"(?im)^([ \t]*(?:\+[0-9A-F]+|[a-z]{3}) )([0-9A-F]{8})(?=[^\r\n]*\r?\n[ \t]*(?:\+[0-9A-F]+|[a-z]{3}) 01100001\b)"),
        Pair = new Regex(@"(?im)^([ \t]*eax )([0-9A-F]{8})(?=[^\r\n]*(?:\r?\n[ \t]*e[bc]x [^\r\n]*){2}\r?\n[ \t]*edx 01100001\b)"),
        Word = new Regex(@"(?im)^([ \t]*(?:\+[0-9A-F]+|e[a-z]{2}) )([0-9A-F]{8})\b(?!  )"),
        Ip = new Regex(@"(?<![\d.])(?!127\.|0\.0\.0\.0)(?:\d{1,3}\.){3}\d{1,3}(?![\d.])"), Mail = new Regex(@"[\w.+-]+@[\w-]+\.[\w.-]+");
    // Words of the logs themselves: as a name they are taken out where names stand, not everywhere.
    static readonly HashSet<string> Common = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "survivor", "host", "client", "friend", "player",
        "partner", "steam", "alien", "isolation", "user", "users", "admin", "game", "public", "default", "peer", "session", "taylor", "ripley", "amanda", "info",
        "warn", "error", "local", "remote", "native", "level", "save", "windows", "none", "name", "pc", "computer", "desktop", "aimp" };
    Regex everyName; int players = 1;
    public const string Me = "PLAYER-1";

    public string PlayerOf(string id) { string p; if (!ids.TryGetValue(id, out p)) ids[id] = p = "PLAYER-" + ++players; return p; }
    public void OwnId(string id) { ids[id] = Me; }
    public void Name(string name, string label) {
        name = (name ?? "").Trim(); if (name.Length < 3 || Common.Contains(name)) return;
        foreach (var e in new[] { Encoding.Default, Encoding.UTF8, Encoding.GetEncoding(System.Globalization.CultureInfo.CurrentCulture.TextInfo.OEMCodePage) })
            RawName(Ini.Bytes.GetString(e.GetBytes(name)), label);
    }
    void RawName(string raw, string label) {
        raw = raw.Trim(); if (raw.Length < 3 || Common.Contains(raw)) return;
        if (!names.ContainsKey(raw)) { names[raw] = label; everyName = null; }
    }
    // Whose log is this? Every text is learned from before the first one is cleaned.
    public string OwnerOf(string text, bool mine) {
        var self = Self.Match(text);
        if (mine) { if (self.Success) OwnId(self.Groups[1].Value); return Me; }
        if (self.Success && !(ids.ContainsKey(self.Groups[1].Value) && ids[self.Groups[1].Value] == Me)) return PlayerOf(self.Groups[1].Value);
        foreach (Match m in Id.Matches(text)) if (PlayerOf(m.Value) != Me) return PlayerOf(m.Value);
        return "PLAYER-2";
    }
    public void Learn(string text, string owner) {
        foreach (var r in new[] { Halves, Pair }) foreach (Match m in r.Matches(text)) if (Convert.ToUInt32(m.Groups[2].Value, 16) > 9999) PlayerOf((Steam.IdBase + Convert.ToUInt32(m.Groups[2].Value, 16)).ToString());
        foreach (Match m in Hello.Matches(text)) RawName(m.Groups[2].Value, PlayerOf(m.Groups[1].Value));
        foreach (Match m in ConfigName.Matches(text)) RawName(m.Groups[2].Value, owner);
        foreach (Match m in Folder.Matches(text)) if (m.Groups[3].Length > 0) RawName(m.Groups[2].Value, owner);
    }
    static bool Standard(string name) { return name.Equals("survivor", StringComparison.OrdinalIgnoreCase); }     // nobody chose it
    static string HexAccount(string id) { return "(?i)(?<![0-9a-f])" + (long.Parse(id) - Steam.IdBase).ToString("x8") + "(?![0-9a-f])"; }
    // Four letters, or two of two bytes: a piece of a text in memory, which can be a name.
    static bool Letters(uint v) {
        Func<uint, bool> l = c => c >= 0x20 && c < 0x7F || c >= 0xC0; uint a = v & 255, b = v >> 8 & 255, c2 = v >> 16 & 255, d = v >> 24;
        return l(a) && l(b) && l(c2) && (l(d) || d == 0) || l(a) && b == 0 && l(c2) && d == 0;
    }
    static string Account(string id) { return (long.Parse(id) - Steam.IdBase).ToString(); }
    string OfAccount(string account) { long n; return long.TryParse(account, out n) && n < 1L << 32 ? PlayerOf((Steam.IdBase + n).ToString()) : "PLAYER-X"; }

    public string Clean(string text, string owner) {
        text = Hello.Replace(text, m => "peer " + m.Groups[1].Value + " said hello: '" + (Standard(m.Groups[2].Value) ? m.Groups[2].Value : PlayerOf(m.Groups[1].Value)) + "'");
        text = ConfigName.Replace(text, m => m.Groups[1].Value + (Standard(m.Groups[2].Value) ? m.Groups[2].Value : owner) + m.Groups[3].Value);
        text = Library.Replace(text, "GAMES");
        text = Folder.Replace(text, m => m.Groups[1].Value + owner + m.Groups[3].Value);
        text = UserData.Replace(text, m => m.Groups[1].Value + OfAccount(m.Groups[2].Value) + "-ID");
        text = Short.Replace(text, m => (m.Groups[3].Success ? OfAccount(m.Groups[3].Value)
            : OfAccount((long.Parse(m.Groups[2].Value) * 2 + int.Parse(m.Groups[1].Value)).ToString())) + "-ID");
        text = Id.Replace(text, m => PlayerOf(m.Value) + "-ID");
        text = HexId.Replace(text, m => PlayerOf(Convert.ToInt64(m.Value, 16).ToString()) + "-ID");
        text = Lobby.Replace(text, m => { string l; if (!lobbies.TryGetValue(m.Value, out l)) lobbies[m.Value] = l = "LOBBY-" + (lobbies.Count + 1); return l; });
        foreach (var p in ids.ToArray()) { var a = Account(p.Key); if (a.Length > 5) text = Regex.Replace(text, @"(?<!\d)" + a + @"(?!\d)", p.Value + "-ID"); text = Regex.Replace(text, HexAccount(p.Key), p.Value + "-ID"); }
        text = Word.Replace(text, m => m.Groups[1].Value + (Letters(Convert.ToUInt32(m.Groups[2].Value, 16)) ? "(letters)" : m.Groups[2].Value));
        text = Mail.Replace(text, "E-MAIL"); text = Server.Replace(text, @"\\COMPUTER"); text = Ip.Replace(text, "IP-ADDRESS");
        var n = Names(); return n == null ? text : n.Replace(text, m => names[m.Value]);
    }
    // Long names go out wherever they stand, short ones only as a whole word.
    Regex Names() {
        if (everyName == null && names.Count > 0) everyName = new Regex(string.Join("|", names.Keys.OrderByDescending(k => k.Length)
            .Select(k => k.Length >= 5 ? Regex.Escape(k) : "(?<![A-Za-z0-9])" + Regex.Escape(k) + "(?![A-Za-z0-9])")), RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        return everyName;
    }
    // Is anything left? Asked of every finished text, and of saves, which cannot be cleaned.
    public bool Holds(string text) {
        if (Id.IsMatch(text) || Lobby.IsMatch(text) || (Names() != null && Names().IsMatch(text))) return true;
        foreach (var id in ids.Keys) {
            var n = long.Parse(id);
            if (Regex.IsMatch(text, HexAccount(id)) || text.Contains(Ini.Bytes.GetString(BitConverter.GetBytes(n))) || Regex.IsMatch(text, @"(?i)(?<![0-9a-f])0?1100001" + (n - Steam.IdBase).ToString("x8"))) return true;
        }
        return false;
    }
    // A save is not text: an account's number alone and names of two bytes a letter count too.
    public bool HoldsAnywhere(string bytes) {
        return Holds(bytes) || ids.Keys.Any(id => bytes.Contains(Ini.Bytes.GetString(BitConverter.GetBytes((uint)(long.Parse(id) - Steam.IdBase))))) ||
            names.Keys.Any(n => bytes.IndexOf(Ini.Bytes.GetString(Encoding.Unicode.GetBytes(n)), StringComparison.OrdinalIgnoreCase) >= 0);
    }
    // A log with a crowd in it is no log of a game for two; every one of them would be looked for in every text.
    public static bool Crowd(string text) {
        return Id.Matches(text).Cast<Match>().Select(m => m.Value).Distinct().Take(41).Count() > 40 || Hello.Matches(text).Cast<Match>().Select(m => m.Groups[2].Value).Distinct().Take(41).Count() > 40 ||
            ConfigName.Matches(text).Cast<Match>().Select(m => m.Groups[2].Value).Distinct().Take(41).Count() > 40 || Folder.Matches(text).Cast<Match>().Select(m => m.Groups[2].Value).Distinct().Take(41).Count() > 40;
    }
}

public static class Report {
    const int MaxFile = 32 << 20;
    static string ReadText(string path) {
        using (var f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            if (f.Length > MaxFile) f.Position = f.Length - MaxFile;
            using (var m = new MemoryStream()) { f.CopyTo(m); return Ini.Bytes.GetString(m.ToArray()); }
        }
    }
    sealed class Item { public string As, Text, Owner; public bool Mine; }

    // Returns the zip's path. `note` gets what the player should know (saves left out).
    public static string Make(Pc pc, string game, bool saves, out string note) {
        note = null; var mod = new Mod(pc, game); var items = new List<Item>(); var skipped = new List<string>();
        Action<string, string, bool> add = (path, name, mine) => {
            try { if (File.Exists(path)) items.Add(new Item { As = name, Text = ReadText(path), Mine = mine }); }
            catch (IOException) { skipped.Add(name); } catch (UnauthorizedAccessException) { skipped.Add(name); }
        };
        foreach (var f in new[] { "aimp.log", "aimp.1.log", "aimp.2.log", "aimp.3.log", "aimp.4.log", "aimp.5.log", "aimp-startup.log", "aimp-crash.txt", "aimp.ini" })
            add(Path.Combine(game, f), f, true);
        var partner = Path.Combine(game, @"aimp-share\partner-logs");
        if (Directory.Exists(partner)) foreach (var d in Directory.GetDirectories(partner).OrderByDescending(x => x, StringComparer.Ordinal).Take(5))
            foreach (var f in Directory.GetFiles(d).Where(x => Regex.IsMatch(Path.GetFileName(x), @"^aimp[\w.-]*\.(log|txt|ini)$", RegexOptions.IgnoreCase)))
                add(f, "partner-logs/" + Path.GetFileName(d) + "/" + Path.GetFileName(f), false);
        foreach (var i in items.Where(x => !x.Mine && Cleaner.Crowd(x.Text)).ToList()) { items.Remove(i); skipped.Add(i.As); }
        if (items.Count == 0) throw new Fault("There is nothing to report yet: no log of the mod in the game's folder.");

        var clean = new Cleaner();
        Accounts(pc, clean);
        clean.Name(pc.UserName, Cleaner.Me); clean.Name(pc.ComputerName, Cleaner.Me + "-PC");
        foreach (var i in items.Where(x => x.Mine)) i.Owner = clean.OwnerOf(i.Text, true);
        foreach (var i in items.Where(x => !x.Mine)) i.Owner = clean.OwnerOf(i.Text, false);
        // A log too short to say whose it is belongs to the same friend as the others of its folder.
        foreach (var g in items.Where(x => !x.Mine).GroupBy(x => Path.GetDirectoryName(x.As))) {
            var sure = g.FirstOrDefault(x => x.Text.Contains("session active: self=")); if (sure != null) foreach (var i in g) i.Owner = sure.Owner; }
        foreach (var i in items) {
            clean.Learn(i.Text, i.Owner);
            if (!i.As.EndsWith("aimp.ini")) continue;
            var ini = new Ini(i.Text); var name = ini.Get("general", "name");
            if (!string.IsNullOrEmpty(name) && !name.Equals("survivor", StringComparison.OrdinalIgnoreCase)) {
                clean.Name(Ini.ToScreen(name), i.Owner); ini.Set("general", "name", i.Owner); i.Text = ini.Text; }
        }
        foreach (var i in items) { i.Text = clean.Clean(i.Text, i.Owner); if (clean.Holds(i.Text)) throw new Fault("The report was not made: a name could not be taken out of " + i.As + "."); }

        var zip = Path.Combine(pc.Desktop, "AlienCompany-report-" + DateTime.Now.ToString("yyyyMMdd-HHmm") + ".zip");
        for (int n = 2; File.Exists(zip); ++n) zip = Path.Combine(pc.Desktop, "AlienCompany-report-" + DateTime.Now.ToString("yyyyMMdd-HHmm") + "-" + n + ".zip");
        int left = 0, kept = 0;
        try {
            using (var z = ZipFile.Open(zip, ZipArchiveMode.Create)) {
                foreach (var i in items) Put(z, i.As, Ini.Bytes.GetBytes(i.Text));
                var folder = Path.Combine(game, @"aimp-share\saves");
                if (saves && Directory.Exists(folder)) foreach (var f in Directory.GetFiles(folder, "*.ais").Where(x => Mod.SharedSave.IsMatch(Path.GetFileName(x)))
                        .OrderByDescending(x => Path.GetFileName(x), StringComparer.Ordinal).Take(3)) {
                    var text = ReadText(f); if (clean.HoldsAnywhere(text)) { ++left; continue; }
                    Put(z, "saves/" + Path.GetFileName(f), Ini.Bytes.GetBytes(text)); ++kept;
                }
                Put(z, "version.txt", Encoding.ASCII.GetBytes(
                    "Alien Company bug report, made " + DateTime.Now.ToString("yyyy-MM-dd HH:mm") + "\r\n" +
                    "mod installed: " + (mod.InstalledVersion ?? "none") + "\r\nmod in the folder of the launcher: " + (mod.KitVersion ?? "none") + "\r\n" +
                    "game files: " + (Mod.RightGame(Path.Combine(game, "AI.exe")) ? "the right ones" : "NOT the ones the mod is made for") + "\r\n" +
                    "set to: " + (mod.Mode ?? "not installed") + ", checkpoint " + mod.Checkpoint + "\r\nWindows " + Environment.OSVersion.Version + "\r\n" +
                    (skipped.Count > 0 ? "could not be read: " + string.Join(", ", skipped) + "\r\n" : "") +
                    (saves ? "saves: " + kept + " put in, " + left + " left out because they hold an id or a name\r\n" : "") +
                    "\r\nPLAYER-1 is whoever made this report, PLAYER-2 and up are the others. Steam ids, names, computer names, user folders and\r\n" +
                    "internet addresses were replaced on that PC before this file was written.\r\n"));
            }
        } catch { try { File.Delete(zip); } catch { } throw; }
        if (left > 0) note = left + (left == 1 ? " save was" : " saves were") + " left out: they hold an id or a name.";
        return zip;
    }
    static void Put(ZipArchive z, string name, byte[] bytes) { using (var s = z.CreateEntry(name, CompressionLevel.Optimal).Open()) s.Write(bytes, 0, bytes.Length); }

    // The Steam accounts that were used on this PC: their ids, login names and display names.
    static void Accounts(Pc pc, Cleaner clean) {
        if (pc.ActiveAccount != 0) clean.OwnId((Steam.IdBase + pc.ActiveAccount).ToString());
        if (string.IsNullOrEmpty(pc.Steam)) return;
        var vdf = Path.Combine(pc.Steam, @"config\loginusers.vdf"); if (!File.Exists(vdf)) return;
        string text; try { text = File.ReadAllText(vdf, Encoding.UTF8); } catch { return; }
        foreach (Match m in Regex.Matches(text, "\"(?:AccountName|PersonaName)\"\\s*\"((?:[^\"\\\\]|\\\\.)*)\"")) clean.Name(Regex.Replace(m.Groups[1].Value, @"\\(.)", "$1"), Cleaner.Me);
    }
}