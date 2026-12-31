// The window of the launcher (Window.xaml is embedded and read at the start: csc has no XAML compiler).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Markup;
using System.Windows.Media;

public sealed class Launcher {
    public readonly Window Window; readonly Pc pc; Mod mod; Saves saves { get { return new Saves(pc, mod); } } bool filling, busy; Action onYes;
    public Action<string> Open = a => Process.Start(new ProcessStartInfo(a) { UseShellExecute = true });
    const string RunGame = "steam://run/214490", Friends = "steam://open/friends";

    T F<T>(string name) where T : class { return (T)Window.FindName(name); }
    Brush B(string key) { return (Brush)Window.FindResource(key); }

    public Launcher(Pc p) {
        pc = p;
        using (var s = typeof(Launcher).Assembly.GetManifestResourceStream("Window.xaml")) Window = (Window)XamlReader.Load(s);
        var game = Steam.FindGame(pc); if (game != null) mod = new Mod(pc, game);
        F<RadioButton>("TabPlay").Checked += (o, e) => Page("PagePlay");
        F<RadioButton>("TabSaves").Checked += (o, e) => { SaveRows(); Page("PageSaves"); };
        F<RadioButton>("TabOptions").Checked += (o, e) => { Options(); Page("PageOptions"); };
        F<RadioButton>("TabInstall").Checked += (o, e) => Page("PageInstall");
        // Nobody chooses a side: the mod sees by the start itself who hosts (src/net/role_policy.h).
        On("Host", () => Go("auto", Chosen())); On("Continue", () => Go("auto", "shared"));
        On("Join", () => { mod.SetMode("auto", null); Refresh(); Say(null);
            Question("Leave the game closed.\n\nIn Steam's friends list, right-click your friend and choose \"Join Game\". Your friend must be in the game's main menu or already playing.",
                "Open the friends list", "Close", () => Open(Friends)); });
        On("Solo", () => Go("off", null));
        On("Install", DoInstall); On("Folder", ChooseFolder, false);
        On("Uninstall", () => Question("Remove the mod from the game? Its settings, logs and the character models go too. Your own saves are not touched, and the saves of your games together stay in the folder aimp-share, the copies of your saves in your documents.",
            "Uninstall", "Cancel", () => { mod.Uninstall(); Refresh(); Say("The mod is removed. The game is as it was."); }));
        On("MakeReport", () => { var saves = F<CheckBox>("Saves").IsChecked == true; Work("Making the report...", () => {
            string note; var zip = Report.Make(pc, mod.Game, saves, out note);
            return "The report is on your desktop: " + Path.GetFileName(zip) + "." + (note == null ? "" : " " + note); }); });
        On("BackupNow", () => { var made = saves.Backup(); SaveRows(); Say(made != null ? "Your saves are copied." : pc.Running(mod.Game) ? "Close Alien: Isolation first, then try again." : saves.List().Any(x => x.Set) ? "Your newest copy already has these saves." : "There are no saves of the game on this PC yet."); });
        On("BackupFolder", () => { if (saves.Home == null || !Directory.Exists(saves.Home)) throw new Fault("There are no copies yet."); Open(saves.Home); });
        On("HowTo", () => { var f = Path.Combine(pc.Kit, "HOW-TO-PLAY.txt"); if (!File.Exists(f)) f = Path.Combine(Path.GetDirectoryName(pc.Kit) ?? "", "HOW-TO-PLAY.txt"); if (!File.Exists(f)) throw new Fault("HOW-TO-PLAY.txt is not beside this window."); Open(f); }, false);
        F<Button>("AskYes").Click += (o, e) => { F<Grid>("Ask").Visibility = Visibility.Collapsed; Try(onYes); };
        F<Button>("AskNo").Click += (o, e) => F<Grid>("Ask").Visibility = Visibility.Collapsed;
        F<Button>("AskNo").IsCancel = true;
        // Coming back from the game: another save, another version.
        Window.Activated += (o, e) => { if (!busy) Try(() => { if (mod != null) CopySaves(); Refresh(); if (F<ScrollViewer>("PageSaves").Visibility == Visibility.Visible) SaveRows(); }); };
        if (mod != null) CopySaves(); Refresh(); if (mod != null && (!mod.Installed || mod.Outdated)) F<RadioButton>("TabInstall").IsChecked = true;
        if (mod == null) Say("Alien: Isolation was not found in your Steam folders. Choose the game's folder under \"Install and help\".");
    }
    void On(string button, Action what, bool needsGame = true) {
        F<Button>(button).Click += (o, e) => Try(() => { if (needsGame && mod == null) throw new Fault("Choose the game's folder first, under \"Install and help\"."); what(); });
    }
    void Try(Action what) {
        if (busy || what == null) return;
        try { what(); } catch (Fault f) { Say(f.Message); } catch (Exception e) { Say("That did not work: " + e.Message); }
    }
    public void Say(string text) { F<TextBlock>("SayText").Text = text ?? ""; F<Border>("SayBox").Visibility = string.IsNullOrEmpty(text) ? Visibility.Collapsed : Visibility.Visible; }
    void Question(string text, string yes, string no, Action then) {
        F<TextBlock>("AskText").Text = text; F<Button>("AskYes").Content = yes; F<Button>("AskNo").Content = no; onYes = then;
        F<Grid>("Ask").Visibility = Visibility.Visible; F<Button>("AskYes").Focus();
    }
    void Page(string name) { foreach (var p in new[] { "PagePlay", "PageSaves", "PageOptions", "PageInstall" }) F<ScrollViewer>(p).Visibility = p == name ? Visibility.Visible : Visibility.Collapsed; Say(null); }
    void Go(string mode, string checkpoint) {
        CopySaves(); mod.SetMode(mode, checkpoint); Refresh(); Open(RunGame);
        Say(mode == "off" ? "The game is starting. Co-op is off." : Chosen() == "auto" ? "The game is starting. Load your save first, then let your friend join through Steam." : "The game is starting. Wait in the main menu; your friend joins you through Steam.");
    }
    string Chosen() { var i = F<ComboBox>("StartAt").SelectedItem as ComboBoxItem; return i == null ? "auto" : (string)i.Tag; }

    // By itself, before anything can change them. It never stands in the way of the game: what went wrong is said on the page "Saves".
    string copyFault; void CopySaves() { try { saves.Backup(); copyFault = null; } catch (Exception e) { copyFault = "Your saves could not be copied: " + e.Message; } }
    void SaveRows() {
        var list = F<StackPanel>("SaveList"); list.Children.Clear(); if (mod == null) return;
        if (copyFault != null) list.Children.Add(new TextBlock { Text = copyFault, TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 12) });
        var all = saves.List(); if (all.Count == 0) list.Children.Add(new TextBlock { Text = "There are no saves of the game on this PC yet.", TextWrapping = TextWrapping.Wrap });
        foreach (var x in all) {
            var e = x; var row = new Grid(); row.ColumnDefinitions.Add(new ColumnDefinition()); row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var words = new StackPanel { Margin = new Thickness(0, 11, 28, 11), VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = e.Title, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
            words.Children.Add(new TextBlock { Text = e.Text, Foreground = B("Soft"), TextWrapping = TextWrapping.Wrap, FontSize = 14 }); row.Children.Add(words);
            var use = new Button { Content = "Use this save", VerticalAlignment = VerticalAlignment.Center, Padding = new Thickness(16, 7, 16, 7), Tag = e }; Grid.SetColumn(use, 1); row.Children.Add(use);
            System.Windows.Automation.AutomationProperties.SetName(use, "Use this save: " + e.Title);
            use.Click += (o, a) => Try(() => Question((e.Set ? "Go back to these campaign saves?" : "Go on from this save?") + "\n\n" + e.Title + "\n" + e.Text +
                (e.Set ? "\n\nThey take the place of your campaign saves." : "\n\nIt takes the place of your campaign's \"Continue\" save. Your mission saves stay.") + " What you have now is copied first.", "Use this save", "Cancel",
                () => { saves.Use(e); if (mod.Installed && mod.Checkpoint != "auto") mod.NewestSave(); F<ComboBox>("StartAt").SelectedIndex = 0; Refresh(); SaveRows(); Say("Done. Choose \"Continue\" in the game to go on from this save."); }));
            list.Children.Add(new Border { BorderBrush = B("Line"), BorderThickness = new Thickness(0, 1, 0, 0), Child = row });
        }
    }

    // Things that take a while: the window stays alive, its buttons wait.
    void Work(string first, Func<string> what) {
        busy = true; Say(first); foreach (var b in Buttons) F<Button>(b).IsEnabled = false;
        var t = new Thread(() => {
            string end; try { end = what(); } catch (Fault f) { end = f.Message; } catch (Exception e) { end = "That did not work: " + e.Message; }
            Window.Dispatcher.BeginInvoke(new Action(() => { busy = false; foreach (var b in Buttons) F<Button>(b).IsEnabled = true; Refresh(); Say(end); }));
        }) { IsBackground = true }; t.Start();
    }
    static readonly string[] Buttons = { "Host", "Continue", "Join", "Solo", "Install", "Uninstall", "Folder", "MakeReport", "BackupNow" };

    void DoInstall() {
        // Nobody is asked about the character model: it is part of the installation, and made only when it is missing or older.
        CopySaves(); mod.Install(); if (!mod.CanPrepare || !mod.ModelsMissing) { Refresh(); Say("Installed. Both of you need the same version."); return; }
        Work("Making your friend's character model. This can take a few minutes...", () => {
            var all = mod.Prepare(l => Window.Dispatcher.BeginInvoke(new Action(() => Say("Making your friend's character model... " + l))));
            return all ? "Installed, with the character model. Both of you need the same version." : "Installed. Some levels could not be prepared; press Repair to try them again.";
        });
    }
    void ChooseFolder() {
        using (var d = new System.Windows.Forms.FolderBrowserDialog { Description = "Choose the folder \"Alien Isolation\" with AI.exe in it", ShowNewFolderButton = false }) {
            if (d.ShowDialog() != System.Windows.Forms.DialogResult.OK) return;
            if (!Steam.IsGame(d.SelectedPath)) throw new Fault("There is no AI.exe in that folder. It is usually called \"Alien Isolation\", inside steamapps\\common.");
            Steam.Remember(pc, d.SelectedPath); mod = new Mod(pc, d.SelectedPath); Refresh(); Say("The game's folder is set.");
        }
    }

    public void Refresh() {
        var there = mod != null && mod.Installed;
        F<TextBlock>("VersionLine").Text = mod == null ? "The game was not found" : mod.VersionLine();
        F<TextBlock>("ModeLine").Text = !there ? "" : mod.Mode == "auto" ? "Co-op is on" : mod.Mode == "host" ? "This PC always hosts (aimp.ini)" : mod.Mode == "client" ? "This PC only joins (aimp.ini)" : "Co-op is off: you play alone";
        var w = mod == null ? null : mod.Warning();
        F<Border>("WarningBox").Visibility = w == null ? Visibility.Collapsed : Visibility.Visible; F<TextBlock>("WarningText").Text = w ?? "";
        F<TextBlock>("FolderLine").Text = mod == null ? "The game's folder was not found." : "The game: " + mod.Game;
        F<Button>("Install").Content = !there ? "Install" : mod.Outdated ? "Update" : "Repair";
        F<Button>("Uninstall").IsEnabled = there;
        foreach (var b in new[] { "Host", "Join", "Solo" }) F<Button>(b).IsEnabled = there;
        if (mod != null && !there) { F<TextBlock>("VersionLine").Text = "The mod is not installed yet: see \"Install and help\""; }

        var shared = there ? mod.NewestShared() : null;
        F<Button>("Continue").Visibility = F<TextBlock>("ContinueText").Visibility = shared == null ? Visibility.Collapsed : Visibility.Visible;
        if (shared != null) { var t = Mod.SharedTime(shared); F<TextBlock>("ContinueText").Text = "You host the newest save of your games together" +
            (t == null ? "" : ", from " + t.Value.ToString("d MMMM, HH:mm", System.Globalization.CultureInfo.InvariantCulture)) + ", whoever was the host then. Your own campaign saves are not used or changed."; }

        var box = F<ComboBox>("StartAt"); var had = box.SelectedItem == null ? (there ? mod.Checkpoint : "auto") : Chosen();
        box.Items.Clear(); box.Items.Add(new ComboBoxItem { Content = "Newest save", Tag = "auto" });
        if (there) foreach (var m in mod.Missions()) box.Items.Add(new ComboBoxItem { Content = "Mission " + m + ": " + Steam.MissionNames[m], Tag = "MSSV" + m.ToString("00") });
        box.SelectedIndex = 0;
        foreach (ComboBoxItem i in box.Items) if (string.Equals((string)i.Tag, had, StringComparison.OrdinalIgnoreCase)) box.SelectedItem = i;
        box.IsEnabled = there;
    }

    // --- the options page, made from options.txt and the installed aimp.ini -------------------------------------------------------
    void Options() {
        var list = F<StackPanel>("OptionList"); list.Children.Clear();
        if (mod == null || !mod.Installed) { list.Children.Add(new TextBlock { Text = "Install the mod first.", Margin = new Thickness(0, 14, 0, 0) }); return; }
        filling = true; var ini = Ini.Load(mod.IniPath); string group = null;
        foreach (var o in Option.Read(Option.Embedded())) {
            var now = ini.Get(o.Section, o.Key); if (now == null) continue;
            if (o.Group != group) { group = o.Group; list.Children.Add(new TextBlock { Text = group, FontSize = 19, FontWeight = FontWeights.Bold, Margin = new Thickness(0, 22, 0, 6) }); }
            var row = new Grid { Margin = new Thickness(0, 0, 0, 0) };
            row.ColumnDefinitions.Add(new ColumnDefinition()); row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(250) });
            var words = new StackPanel { Margin = new Thickness(0, 11, 28, 11) };
            words.Children.Add(new TextBlock { Text = o.Title, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
            words.Children.Add(new TextBlock { Text = o.Text, Foreground = B("Soft"), TextWrapping = TextWrapping.Wrap, FontSize = 14 });
            row.Children.Add(words);
            var c = Control(o, now); c.VerticalAlignment = VerticalAlignment.Center; Grid.SetColumn(c, 1); row.Children.Add(c);
            System.Windows.Automation.AutomationProperties.SetName(c, o.Title);
            list.Children.Add(new Border { BorderBrush = B("Line"), BorderThickness = new Thickness(0, 1, 0, 0), Child = row });
        }
        filling = false;
    }
    Control Control(Option o, string now) {
        var choices = o.Choices();
        if (choices == null) {
            var box = new TextBox { Text = Ini.ToScreen(now), Tag = Ini.ToScreen(now) };
            box.LostKeyboardFocus += (s, e) => { if (box.Text.Trim() == (string)box.Tag) return;
                var v = o.Check(box.Text); if (v == null) { box.Text = (string)box.Tag; Say("\"" + o.Title + "\" was not changed: " + (o.Kind.StartsWith("number") ? "a number from " + o.Kind.Split(' ')[1] + " to " + o.Kind.Split(' ')[2] : "1 to " + o.Kind.Split(' ')[1] + " characters") + "."); return; }
                var before = (string)box.Tag; box.Text = v; box.Tag = v; if (!Write(o, Ini.FromScreen(v))) { box.Text = before; box.Tag = before; } };
            return box;
        }
        var pick = new ComboBox();
        foreach (var x in choices) pick.Items.Add(new ComboBoxItem { Content = x[1], Tag = x[0] });
        if (!choices.Any(x => x[0] == now)) pick.Items.Add(new ComboBoxItem { Content = "As written: " + now, Tag = now });
        foreach (ComboBoxItem i in pick.Items) if ((string)i.Tag == now) pick.SelectedItem = i;
        object last = pick.SelectedItem;
        pick.SelectionChanged += (s, e) => { if (filling) return; if (Write(o, (string)((ComboBoxItem)pick.SelectedItem).Tag)) last = pick.SelectedItem; else { filling = true; pick.SelectedItem = last; filling = false; } };
        return pick;
    }
    bool Write(Option o, string value) {
        try { if (busy) return false; mod.SetOption(o.Section, o.Key, value); Say("Saved. It counts from the next start of the game."); return true; }
        catch (Fault f) { Say(f.Message); } catch (Exception e) { Say("That could not be saved: " + e.Message); }
        return false;
    }
}