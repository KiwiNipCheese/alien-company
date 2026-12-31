using System.Security.Cryptography;

// The step a player runs once per PC: makes the level packages the DLL serves (src/game/level_package.h) from this
// PC's own installed game. Reads the game folder, writes only below the package folder. Re-running it skips levels
// whose package still belongs to the installed files, so it can be interrupted and repeated.
static class Prepare {
    // The session levels that do not ship Taylor: the partner is her in every level. The first five have another complete person, who was the partner there before.
    public static readonly string[] DefaultLevels={"TECH_COMMS","TECH_HUB","HAB_AIRPORT","SCI_ANDROIDLAB","SCI_HOSPITALUPPER",
        "TECH_RND","TECH_RND_HZDLAB","TECH_MUTHRCORE","HAB_CORPORATEPENT",
        "SCI_HOSPITALLOWER","ENG_REACTORCORE","ENG_ALIEN_NEST","ENG_TOWPLATFORM",
        "BSP_TORRENS"};      // ships Taylor, but not in the space suit (SuitPort.cs)
    // Beside package.txt, which older versions of the mod read too: the suited Taylor in this package. Without it a suit level is made again, once.
    const string SuitMark="suit.txt",SuitVersion="aimp-suit 2\n";
    static bool Suited(string package,string level)=>!SuitPort.Levels.Contains(level)||File.Exists(Path.Combine(package,SuitMark))&&File.ReadAllText(Path.Combine(package,SuitMark))==SuitVersion;
    static string Hash(string path){using var file=File.OpenRead(path);return Convert.ToHexString(SHA256.HashData(file)).ToLowerInvariant();}
    // package.txt lists all files with both hashes; "end" closes a complete one. Returns the version of a package that belongs to
    // the installed files: 1 whole files, 2 pieces (LevelOverlay), 0 none.
    static int Current(string package,string installed){
        var manifest=Path.Combine(package,"package.txt");if(!File.Exists(manifest))return 0;
        var lines=File.ReadAllLines(manifest);if(lines.Length==0||lines[^1]!="end")return 0;
        int version=lines[0]=="aimp-level-package 2"?2:lines[0]=="aimp-level-package 1"?1:0;
        var rows=lines.Where(l=>l.StartsWith("file ")).Select(l=>l.Split(' ')).ToArray();
        bool good=version!=0&&rows.Length==16&&rows.All(r=>{
            if(r.Length!=(version==2&&r[2]!=r[4]?8:6)||!File.Exists(Path.Combine(installed,r[1]))||Hash(Path.Combine(installed,r[1]))!=r[4])return false;
            if(r[2]==r[4])return true;
            var file=Path.Combine(package,r[1])+(version==2?".ovl":"");return File.Exists(file)&&Hash(file)==r[version==2?6:2];});
        return good?version:0;
    }
    // A package of whole files (version 1, checked) as pieces of the installed files: ~11 MB instead of ~550.
    static long Shrink(string package,string installed,string output){
        Directory.CreateDirectory(output);long bytes=0;var text=new List<string>();
        foreach(var line in File.ReadAllLines(Path.Combine(package,"package.txt"))){
            if(line=="aimp-level-package 1"){text.Add("aimp-level-package 2");continue;}
            var r=line.Split(' ');if(r[0]!="file"||r[2]==r[4]){text.Add(line);continue;}
            var overlay=Path.Combine(output,r[1])+".ovl";Directory.CreateDirectory(Path.GetDirectoryName(overlay)!);
            long n=LevelOverlay.Write(Path.Combine(package,r[1]),Path.Combine(installed,r[1]),overlay);bytes+=n;
            text.Add($"{line} {Hash(overlay)} {n}");
        }
        File.WriteAllText(Path.Combine(output,"package.txt"),string.Join('\n',text)+"\n");return bytes;   // last: it proves the rest
    }
    public static int Run(string gameArg,string outputArg,string selection){
        var game=Path.GetFullPath(gameArg);var output=Path.GetFullPath(outputArg);var production=Path.Combine(game,"DATA","ENV","PRODUCTION");
        if(!File.Exists(Path.Combine(game,"AI.exe"))||!Directory.Exists(production))throw new DirectoryNotFoundException("Not an Alien: Isolation folder: "+game);
        // Inside the game only the mod's own folder is a valid target.
        if((output+Path.DirectorySeparatorChar).StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)&&
           !output.Equals(Path.Combine(game,"aimp-packages"),StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Packages inside the game folder belong in aimp-packages");
        var levels=selection==""?DefaultLevels:selection.ToUpperInvariant().Split(',');
        if(levels.Any(l=>l.Length is 0 or >64||l.Any(c=>!char.IsAsciiLetterOrDigit(c)&&c!='_')||!Directory.Exists(Path.Combine(production,l))))
            throw new ArgumentException("Unknown level in "+selection);
        var source=Path.Combine(production,"BSP_TORRENS");Directory.CreateDirectory(output);int failed=0;
        foreach(var level in levels){
            var target=Path.Combine(output,level);var installed=Path.Combine(production,level);var partial=target+".partial";
            var watch=System.Diagnostics.Stopwatch.StartNew();
            try {
                int current=Suited(target,level)?Current(target,installed):0;var small=target+".small";if(Directory.Exists(small))Directory.Delete(small,true);
                if(current==2){Console.WriteLine($"{level}: ready");continue;}
                if(current==1){   // made by an older version of this tool: 7 GB for all levels
                    long n=Shrink(target,installed,small);Directory.Delete(target,true);Directory.Move(small,target);
                    Console.WriteLine($"{level}: ready, now {n>>20} MB");continue;}
                long needed=Port.Files.Sum(f=>new FileInfo(Path.Combine(installed,f)).Length)+(64L<<20);
                long free=new DriveInfo(Path.GetPathRoot(output)!).AvailableFreeSpace;
                if(free<needed)throw new IOException($"{needed>>20} MB free space needed, {free>>20} MB available");
                if(Directory.Exists(partial))Directory.Delete(partial,true);
                var console=Console.Out;Console.SetOut(TextWriter.Null);
                try {Port.Run(game,source,partial,level);}finally {Console.SetOut(console);}
                long bytes=Shrink(partial,installed,small);if(SuitPort.Levels.Contains(level))File.WriteAllText(Path.Combine(small,SuitMark),SuitVersion);
                Directory.Delete(partial,true);if(Directory.Exists(target))Directory.Delete(target,true);Directory.Move(small,target);
                Console.WriteLine($"{level}: prepared in {watch.Elapsed.TotalSeconds:F0} s, {bytes>>20} MB");
            } catch(Exception e){
                ++failed;Console.WriteLine($"{level}: FAILED, the level stays as installed: {e.Message}");
                foreach(var left in new[]{partial,target+".small"})try {if(Directory.Exists(left))Directory.Delete(left,true);}catch(IOException){}
            }
        }
        return failed==0?0:1;
    }
}
