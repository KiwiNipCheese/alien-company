using CATHODE;
using CATHODE.Scripting;
using CathodeLib;
using System.Text.Json;

// Offline asset preparation. Never opens a live process or saves a game archive.
if(args.Length==1&&args[0]=="self-test"){AssetTests.Run();return;}
if(args.Length==4&&args[0]=="measure-overlays"){LevelOverlay.Measure(args[1],args[2],args[3]);return;}
if(args.Length==3&&args[0]=="repair-formats"){RepairFormats.Run(args[1],args[2]);return;}
if(args.Length is 3 or 4&&args[0]=="prepare"){Environment.Exit(Prepare.Run(args[1],args[2],args.Length==4?args[3]:""));return;}
if(args.Length==5&&args[0]=="stage-many"){Batch.Run(args[1],args[2],args[3],args[4]);return;}
if(args.Length==4&&args[0]=="stage"){Port.Run(args[1],args[2],args[3]);return;}
if(args.Length==5&&args[0]=="stage"){Port.Run(args[1],args[2],args[3],args[4]);return;}
if(args.Length!=3)throw new ArgumentException("CharacterAssets <game> <source-level> <report.json>");
var game=Path.GetFullPath(args[0]);
var source=Path.GetFullPath(args[1]);
var report=Path.GetFullPath(args[2]);
if(report.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||File.Exists(report))
    throw new ArgumentException("Report must be new and outside the game directory");
var commands=new Commands(Path.Combine(source,"WORLD/COMMANDS.PAK"),null!,null!,null!);
if(!commands.Loaded)throw new InvalidDataException("Commands failed to load");
var roots=commands.Entries.Where(c=>c.name.Contains("DisplayModel",StringComparison.OrdinalIgnoreCase)&&
    (c.name.EndsWith("TAYLOR",StringComparison.OrdinalIgnoreCase)||c.name.EndsWith("TAYLOR_GP",StringComparison.OrdinalIgnoreCase)||
     c.name.EndsWith("E_RIPLEY",StringComparison.OrdinalIgnoreCase)||c.name.EndsWith("RIPLEY",StringComparison.OrdinalIgnoreCase))).ToArray();
var visited=new HashSet<uint>();var rows=new List<object>();
void Visit(Composite c){
    if(!visited.Add(c.shortGUID.AsUInt32))return;
    var resources=new List<object>();
    foreach(var f in c.functions){
        var refs=new List<ResourceReference>(f.resources??new());
        foreach(var p in f.parameters)if(p.content is cResource r)refs.AddRange(r.value);
        resources.Add(new {id=f.shortGUID.AsUInt32,type=f.function.ToString(),
            parameters=f.parameters.Select(p=>new{name=p.name.ToString(),value=p.content?.ToString()}).ToArray(),
            resources=refs.Select(r=>new{type=r.resource_type.ToString()}).ToArray()});
        if(!f.function.IsFunctionType){var child=commands.GetComposite(f.function);if(child==null)throw new InvalidDataException("Unresolved composite");Visit(child);}
    }
    rows.Add(new{name=c.name,id=c.shortGUID.AsUInt32,hex=c.shortGUID.AsUInt32.ToString("X8"),functions=resources});
}
foreach(var root in roots)Visit(root);
Directory.CreateDirectory(Path.GetDirectoryName(report)!);
File.WriteAllText(report,JsonSerializer.Serialize(new{source,roots=roots.Select(c=>new{c.name,id=c.shortGUID.AsUInt32,hex=c.shortGUID.AsUInt32.ToString("X8")}),composites=rows},new JsonSerializerOptions{WriteIndented=true}));
Console.WriteLine(JsonSerializer.Serialize(new{report,roots=roots.Select(c=>new{c.name,hex=c.shortGUID.AsUInt32.ToString("X8")}),composites=rows.Count}));
