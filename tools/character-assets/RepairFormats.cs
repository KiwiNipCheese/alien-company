using System.Text.Json.Nodes;
using System.Security.Cryptography;

static class RepairFormats {
    public static void Run(string input,string output){
        input=Path.GetFullPath(input);output=Path.GetFullPath(output);
        if(Directory.Exists(output)||!output.StartsWith(Path.GetDirectoryName(input)!+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Repair output must be a fresh sibling staging directory");
        var manifest=JsonNode.Parse(File.ReadAllText(Path.Combine(input,"validated-package.json")))!;
        var artifacts=manifest["artifacts"]!.AsArray();
        if(artifacts.Count!=16)throw new InvalidDataException("Package shape");
        foreach(var entry in artifacts){
            string relative=entry!["file"]!.GetValue<string>();
            if(relative.Contains("..")||Path.IsPathRooted(relative)||relative.Contains(':'))throw new InvalidDataException("Package path");
            var from=Path.GetFullPath(Path.Combine(input,relative));var to=Path.GetFullPath(Path.Combine(output,relative));
            if(!from.StartsWith(input+Path.DirectorySeparatorChar)||!to.StartsWith(output+Path.DirectorySeparatorChar))throw new InvalidDataException("Package escape");
            if(Port.Hash(from)!=entry["sha256"]!.GetValue<string>())throw new InvalidDataException("Source hash mismatch");
            Directory.CreateDirectory(Path.GetDirectoryName(to)!);File.Copy(from,to,false);
        }
        VertexFormats.Normalize(Path.Combine(output,"RENDERABLE/MODELS_LEVEL.BIN"));
        foreach(var entry in artifacts){var path=Path.Combine(output,entry!["file"]!.GetValue<string>());entry["sha256"]=Port.Hash(path);entry["bytes"]=new FileInfo(path).Length;}
        manifest["nativeValidated"]=false;manifest["vertexFormatsCanonicalized"]=true;
        File.WriteAllText(Path.Combine(output,"validated-package.json"),manifest.ToJsonString(new(){WriteIndented=true}));
    }
}
