using System.Text.Json;

// One preparation entry point for explicit production-map selections. Each map
// gets its own native indices, hashes and independently restorable package.
static class Batch {
    public static void Run(string game,string source,string output,string selection){
        output=Path.GetFullPath(output);game=Path.GetFullPath(game);
        if(Directory.Exists(output)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Batch output must be fresh and outside the game");
        var levels=selection.Split(',');
        if(levels.Length<1||levels.Length>64||levels.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=levels.Length||
           levels.Any(l=>l.Length<1||l.Length>64||l.Any(c=>!char.IsAsciiLetterOrDigit(c)&&c!='_')))
            throw new ArgumentException("Provide distinct comma-separated production level names");
        foreach(var level in levels)if(!Directory.Exists(Path.Combine(game,"DATA/ENV/PRODUCTION",level)))
            throw new DirectoryNotFoundException(level);
        Directory.CreateDirectory(output);
        var results=new List<object>();bool failed=false;
        foreach(var level in levels){
            var package=Path.Combine(output,level);
            try {
                Port.Run(game,source,package,level);
                results.Add(new{level,package,prepared=true,error=(string?)null});
            } catch(Exception e){
                results.Add(new{level,package,prepared=false,error=e.Message});failed=true;
            }
            File.WriteAllText(Path.Combine(output,"batch.json"),JsonSerializer.Serialize(new{schema=1,source,results,nativeValidated=false},new JsonSerializerOptions{WriteIndented=true}));
        }
        if(failed)throw new InvalidDataException("Some maps could not be prepared; inspect batch.json. Nothing was installed.");
    }
}
