using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;

[assembly: AssemblyTitle("Alien Company")]
[assembly: AssemblyProduct("Alien Company")]
[assembly: AssemblyDescription("Launcher of the Alien: Isolation co-op mod")]
[assembly: AssemblyVersion("1.0.0.0")]

public static class Start {
    [STAThread] public static int Main(string[] args) {
        var pc = Pc.This();
        if (args.Contains("--report")) {          // Report.bat
            string text; int code = 0;
            try {
                var game = Steam.FindGame(pc); if (game == null) throw new Fault("Alien: Isolation was not found. Open \"Alien Company.exe\" and choose the game's folder.");
                string note; var zip = Report.Make(pc, game, args.Contains("--saves"), out note);
                text = "The report is on your desktop: " + Path.GetFileName(zip) + "\n\nIt was not sent anywhere." + (note == null ? "" : "\n\n" + note);
            } catch (Exception e) { text = e.Message; code = 1; }
            MessageBox.Show(text, "Alien Company"); return code;
        }
        try { new Application().Run(new Launcher(pc).Window); return 0; }
        catch (Exception e) { MessageBox.Show("The window could not be opened: " + e.Message + "\n\nInstall.bat, Together.bat and Solo.bat in the folder \"files\" do the same.", "Alien Company"); return 1; }
    }
}