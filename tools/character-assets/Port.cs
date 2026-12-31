using CATHODE;
using CATHODE.Scripting;
using CATHODE.Scripting.Internal.Parsers;
using CathodeLib;
using CathodeLib.ObjectExtensions;
using ReferenceEqualityComparer = System.Collections.Generic.ReferenceEqualityComparer;
using System.Security.Cryptography;
using System.Text.Json;

// Narrow Taylor transfer into a NEW staging directory. No Level.Save(): that
// broad helper rewrites traversal and unrelated level files. No live file writes.
static class Port {
    public const string StockTechComms="42fd34d7faf7ea9a22b961d7c6a0c12700fa90327ca1f796f445cc958ecbdd3a";
    public static readonly string[] Files={"RENDERABLE/LEVEL_TEXTURES.ALL.PAK","RENDERABLE/LEVEL_SHADERS_DX11.PAK",
        "RENDERABLE/LEVEL_MODELS.MTL","RENDERABLE/LEVEL_MODELS.PAK","RENDERABLE/MODELS_LEVEL.BIN",
        "WORLD/COLLISION.BIN","WORLD/MORPH_TARGET_DB.BIN","WORLD/REDS.BIN",
        "WORLD/ENVIRONMENT_ANIMATION.DAT","WORLD/COMMANDS.PAK","WORLD/COLLISION.MAP","WORLD/MATERIAL_MAPPINGS.PAK",
        "RENDERABLE/LEVEL_MODELS.CST","RENDERABLE/LEVEL_SHADERS_DX11_BIN.PAK","RENDERABLE/LEVEL_SHADERS_DX11_IDX_REMAP.PAK",
        "RENDERABLE/LEVEL_TEXTURE_HEADERS.ALL.BIN"};
    public static string Hash(string path)=>Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
    sealed class Bundle {
        public Textures Textures;public Shaders Shaders;public Materials Materials;public Models Models;
        public Collisions Collisions;public MorphTargets Morphs;public RenderableElements Reds;
        public EnvironmentAnimations Animations;public Commands Commands;
        public Bundle(string path,Textures global,AnimationStrings names){
            Console.WriteLine("Loading asset bundle: "+path);
            Textures=new(Path.Combine(path,Files[0]));Shaders=new(Path.Combine(path,Files[1]));
            Collisions=new(Path.Combine(path,"WORLD/COLLISION.BIN"));Morphs=new(Path.Combine(path,"WORLD/MORPH_TARGET_DB.BIN"));
            Materials=new(Path.Combine(path,Files[2]),global,Textures,Shaders);
            Models=new(Path.Combine(path,Files[3]),Materials,Collisions,Morphs);
            Reds=new(Path.Combine(path,"WORLD/REDS.BIN"),Models,Materials);
            Animations=new(Path.Combine(path,"WORLD/ENVIRONMENT_ANIMATION.DAT"),names);
            var maps=new MaterialMappings(Path.Combine(path,"WORLD/MATERIAL_MAPPINGS.PAK"));
            var collisionMaps=new CollisionMaps(Path.Combine(path,"WORLD/COLLISION.MAP"),Materials,maps);
            Commands=new(Path.Combine(path,"WORLD/COMMANDS.PAK"),Animations,collisionMaps,Reds);
            if(!Textures.Loaded||!Shaders.Loaded||!Materials.Loaded||!Models.Loaded||!Reds.Loaded||!Animations.Loaded||!Commands.Loaded)
                throw new InvalidDataException($"Asset load flags textures={Textures.Loaded} shaders={Shaders.Loaded} materials={Materials.Loaded} models={Models.Loaded} reds={Reds.Loaded} animations={Animations.Loaded} commands={Commands.Loaded}");
        }
    }
    static IEnumerable<Models.CS2.Component.LOD.Submesh> Meshes(Models.CS2 model)=>
        model.Components.SelectMany(c=>c.LODs).SelectMany(l=>l.Submeshes);
    static IEnumerable<ResourceReference> Resources(Composite c)=>c.functions.SelectMany(f=>
        (f.resources??new()).Concat(f.parameters.Where(p=>p.content is cResource).SelectMany(p=>((cResource)p.content).value)));
    static AnimationStrings Names(string game)=>new(Animation(game,n=>n.EndsWith("ANIM_STRING_DB_DEBUG.BIN",StringComparison.OrdinalIgnoreCase)));
    static SkeletonFile Skeleton(string game,string name){
        uint h=2166136261;foreach(var c in name)h=unchecked((h^(byte)c)*16777619u);
        return new(Animation(game,n=>n.EndsWith("\\SKELE\\SK\\"+h,StringComparison.OrdinalIgnoreCase)));
    }
    static byte[] Animation(string game,Predicate<string> wanted){
        // Retain only the selected entry, not the entire animation archive.
        using var r=new BinaryReader(File.OpenRead(Path.Combine(game,"DATA/GLOBAL/ANIMATION.PAK")));
        if(new string(r.ReadChars(4))!="PAK2")throw new InvalidDataException("PAK2 header");
        long offset=r.ReadInt32()+16L;int count=r.ReadInt32(),alignment=r.ReadInt32();
        if(offset<16||offset>16777216||count<1||count>100000||alignment<1||alignment>65536)
            throw new InvalidDataException("PAK2 bounds");
        var names=System.Text.Encoding.ASCII.GetString(r.ReadBytes((int)offset-16)).Split('\0');
        var bounds=new long[count+1];bounds[0]=offset+count*4L;
        for(int i=0;i<count;i++)bounds[i+1]=r.ReadInt32();
        int index=Array.FindIndex(names,0,count,wanted);
        if(index<0)throw new InvalidDataException("Animation names absent");
        long start=((bounds[index]+alignment-1)/alignment)*alignment,length=bounds[index+1]-start;
        if(length<=0||length>33554432||start<bounds[0]||start+length>r.BaseStream.Length)throw new InvalidDataException("Animation names bounds");
        r.BaseStream.Position=start;return r.ReadBytes((int)length);
    }
    public static void Run(string gameArg,string sourceArg,string outputArg,string level="TECH_COMMS"){
        var game=Path.GetFullPath(gameArg);var source=Path.GetFullPath(sourceArg);var output=Path.GetFullPath(outputArg);
        if(string.IsNullOrWhiteSpace(level)||level.Length>64||level.Any(c=>!char.IsAsciiLetterOrDigit(c)&&c!='_'))
            throw new ArgumentException("Level must be a single production-level name");
        var destination=Path.Combine(game,"DATA/ENV/PRODUCTION",level);
        if(!Directory.Exists(destination))throw new DirectoryNotFoundException(destination);
        // Inside the game folder only the mod's own package folder (Prepare.cs); never DATA.
        if(Directory.Exists(output)||output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)&&
           !output.StartsWith(Path.Combine(game,"aimp-packages")+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Staging output must be fresh and outside game");
        bool suits=SuitPort.Levels.Contains(level,StringComparer.OrdinalIgnoreCase);
        Directory.CreateDirectory(output);
        var manifest=new Dictionary<string,object>();
        foreach(var file in Files){
            var from=Path.Combine(destination,file);var to=Path.Combine(output,file);
            Directory.CreateDirectory(Path.GetDirectoryName(to)!);File.Copy(from,to,false);
            manifest[file]=new{originalSha256=Hash(from),bytes=new FileInfo(from).Length};
        }
        File.WriteAllText(Path.Combine(output,"source-manifest.json"),JsonSerializer.Serialize(manifest,new JsonSerializerOptions{WriteIndented=true}));
        var global=new Textures(Path.Combine(game,"DATA/ENV/GLOBAL/WORLD/GLOBAL_TEXTURES.ALL.PAK"));
        var names=Names(game);var donor=new Bundle(source,global,names);var target=new Bundle(output,global,names);
        var original=donor.Commands.Entries.Single(c=>c.name=="DisplayModel:TAYLOR");
        if(original.shortGUID.AsUInt32!=0x6D1DCF62)throw new InvalidDataException("Unexpected Taylor identity");
        // A level that ships her (BSP_TORRENS), or whose installed files had her put in by hand, only gets the suit.
        bool there=target.Commands.GetComposite(original.shortGUID)!=null;
        if(there&&!suits)throw new InvalidDataException("Duplicate Taylor identity");
        if(!there&&level.Equals("TECH_COMMS",StringComparison.OrdinalIgnoreCase)&&Hash(Path.Combine(destination,"WORLD/COMMANDS.PAK"))!=StockTechComms)
            throw new InvalidDataException("Expected untouched TECH_COMMS commands");
        var added=new List<Composite>();
        if(original.functions.Any(f=>!f.function.IsFunctionType))throw new InvalidDataException("Unexpected child composite");
        var composite=original.Copy();
        // Correct the library's Models.ImportEntry source/newModel ownership bug
        // locally. Reuse its material/texture/shader/collision/morph importers.
        var meshMap=new Dictionary<Models.CS2.Component.LOD.Submesh,Models.CS2.Component.LOD.Submesh>(ReferenceEqualityComparer.Instance);
        Models.CS2.Component.LOD.Submesh ImportMesh(Models.CS2.Component.LOD.Submesh mesh){
            if(meshMap.TryGetValue(mesh,out var existing))return existing;
            var model=donor.Models.FindModel(mesh)??throw new InvalidDataException("Missing donor mesh owner");
            if(!model.Name.Contains("\\TAYLOR\\",StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("Unexpected model dependency "+model.Name);
            var copy=model.Copy();var before=Meshes(model).ToArray();var after=Meshes(copy).ToArray();
            if(before.Length!=after.Length)throw new InvalidDataException("Mesh copy shape changed");
            for(int i=0;i<before.Length;i++){
                after[i].Material=target.Materials.ImportEntry(before[i].Material);
                after[i].WeightedCollision=target.Collisions.ImportEntry(before[i].WeightedCollision);
                after[i].MorphAnimSet=target.Morphs.ImportEntry(before[i].MorphAnimSet);
                meshMap.Add(before[i],after[i]);
            }
            target.Models.Entries.Add(copy);return meshMap[mesh];
        }
        var redMap=new Dictionary<RenderableElements.Element,RenderableElements.Element>(ReferenceEqualityComparer.Instance);
        List<RenderableElements.Element> ImportReds(List<RenderableElements.Element> sourceElements){
            var result=new List<RenderableElements.Element>();
            foreach(var e in sourceElements){
                if(redMap.TryGetValue(e,out var exists)){result.Add(exists);continue;}
                if(e.ModelLocation!=PakLocation.LEVEL||e.MaterialLocation!=PakLocation.LEVEL)throw new InvalidDataException("Unsupported global renderable");
                var copy=e.Copy();copy.Model=ImportMesh(e.Model);copy.Material=target.Materials.ImportEntry(e.Material);
                copy.LODs=new();redMap.Add(e,copy);target.Reds.Entries.Add(copy);result.Add(copy);
            }
            foreach(var e in sourceElements)redMap[e].LODs=ImportReds(e.LODs);
            return result;
        }
        // Pair resource references from the original rather than deep-copied
        // graphs: all ownership maps use original object identity.
        if(!there){
        var srcRefs=Resources(original).ToArray();var dstRefs=Resources(composite).ToArray();
        if(srcRefs.Length!=dstRefs.Length)throw new InvalidDataException("Resource copy changed shape");
        for(int i=0;i<srcRefs.Length;i++){
            switch(srcRefs[i].resource_type){
                case ResourceType.ANIMATED_MODEL:
                    var animation=srcRefs[i].AnimatedModel??throw new InvalidDataException("Missing animation binding");
                    dstRefs[i].AnimatedModel=animation.Copy();
                    dstRefs[i].AnimatedModel.ResourceIndex=target.Animations.Entries.Count;
                    target.Animations.Entries.Add(dstRefs[i].AnimatedModel);break;
                case ResourceType.RENDERABLE_INSTANCE:dstRefs[i].RenderableInstance=ImportReds(srcRefs[i].RenderableInstance);break;
                default:throw new InvalidDataException("Unsupported dependency "+srcRefs[i].resource_type);
            }
        }
        target.Commands.Entries.Add(composite);added.Add(composite);
        }
        var suitMeshes=suits?AddSuits(game,donor,target,names,original,added):new();
        // Saving any table may reorder existing entries. Retain every old index
        // and REFUSE the staged package if a dependent file would need remapping.
        var checks=new List<(string table,int old,Func<int> current)>();
        void Pin<T>(string table,IEnumerable<T> items,Func<T,int> index){foreach(var item in items){int old=index(item);if(old>=0)checks.Add((table,old,()=>index(item)));}}
        Pin("textures",target.Textures.Entries,target.Textures.GetWriteIndex);Pin("shaders",target.Shaders.Entries,target.Shaders.GetWriteIndex);
        Pin("materials",target.Materials.Entries,target.Materials.GetWriteIndex);Pin("models",target.Models.Entries.SelectMany(Meshes),target.Models.GetWriteIndex);
        Pin("collision",target.Collisions.Entries,target.Collisions.GetWriteIndex);Pin("morph",target.Morphs.Entries,target.Morphs.GetWriteIndex);
        Pin("reds",target.Reds.Entries,e=>target.Reds.GetWriteIndex(new List<RenderableElements.Element>{e}));Pin("animations",target.Animations.Entries,target.Animations.GetWriteIndex);
        Console.WriteLine("Saving staged dependencies only");
        target.Textures.Save();target.Shaders.Save();target.Collisions.Save();target.Morphs.Save();
        target.Materials.Save();target.Models.Save();target.Reds.Save();target.Animations.Save();
        // The library omits orphaned mesh rows, not just their ordering. Preserve
        // the original model metadata/payload and append ONLY Taylor's rows.
        ModelAppend.Run(destination,output,meshMap.Values.Concat(suitMeshes).Select(m=>target.Models.GetWriteIndex(m)).Order().ToArray(),(there?0:36)+suitMeshes.Count);
        var drift=checks.Select(check=>new{check.table,check.old,current=check.current()}).Where(c=>c.table!="models"&&c.old!=c.current).ToArray();
        if(drift.Length!=0){
            File.WriteAllText(Path.Combine(output,"index-drift.json"),JsonSerializer.Serialize(drift));
            throw new InvalidDataException("Existing resource index changed; staging NOT deployable: "+JsonSerializer.Serialize(drift.GroupBy(d=>d.table).Select(g=>new{table=g.Key,count=g.Count(),first=g.First()})));
        }
        foreach(var one in added)AppendComposite(Path.Combine(output,"WORLD/COMMANDS.PAK"),one,target.Animations,target.Reds);
        Console.WriteLine("Reloading staged dependencies");
        var verify=new Bundle(output,global,names);
        var roundtrip=verify.Commands.Entries.Single(c=>c.shortGUID.AsUInt32==0x6D1DCF62);
        var mesh=verify.Models.Entries.Single(m=>m.Name.Contains("\\TAYLOR\\",StringComparison.OrdinalIgnoreCase));
        if(Meshes(mesh).Count()!=36)throw new InvalidDataException("Taylor submesh count differs");
        foreach(var r in added.SelectMany(a=>Resources(verify.Commands.Entries.Single(c=>c.shortGUID==a.shortGUID))).Concat(Resources(roundtrip))){
            if(r.resource_type==ResourceType.ANIMATED_MODEL&&r.AnimatedModel==null)throw new InvalidDataException("Lost animation reference");
            if(r.resource_type==ResourceType.RENDERABLE_INSTANCE&&(r.RenderableInstance.Count==0||r.RenderableInstance.Any(e=>e.Model==null||e.Material==null)))
                throw new InvalidDataException("Lost geometry/material reference");
        }
        var artifacts=Files.Select(file=>new{file,sha256=Hash(Path.Combine(output,file)),bytes=new FileInfo(Path.Combine(output,file)).Length,
            originalSha256=Hash(Path.Combine(destination,file))}).ToArray();
        File.WriteAllText(Path.Combine(output,"validated-package.json"),JsonSerializer.Serialize(new{schema=2,level,source,destination,
            display="TAYLOR",displayGuid="6D1DCF62",existingResourceIndicesPreserved=true,submeshes=36,
            nativeValidated=false,artifacts},new JsonSerializerOptions{WriteIndented=true}));
        WriteRuntimePackage(output,level,artifacts.Select(a=>(a.file,a.sha256,a.bytes,a.originalSha256,new FileInfo(Path.Combine(destination,a.file)).Length)));
        Console.WriteLine("Staged and reloaded; NOT installed: "+output);
    }
    // The suited Taylor (SuitPort.cs): one mesh, a composite for each colour the player wears in this level. Returns the new meshes.
    static List<Models.CS2.Component.LOD.Submesh> AddSuits(string game,Bundle hers,Bundle target,AnimationStrings names,Composite taylor,List<Composite> added){
        var crew=new Bundle(Path.Combine(game,"DATA/ENV/PRODUCTION",SuitPort.Source),new Textures(Path.Combine(game,"DATA/ENV/GLOBAL/WORLD/GLOBAL_TEXTURES.ALL.PAK")),names);
        var source=crew.Commands.Entries.Single(c=>c.name==SuitPort.Body);
        SkeletonFile her=Skeleton(game,"TAYLOR"),suit=Skeleton(game,SuitPort.Skeleton),mans=Skeleton(game,"SPACESUIT_MEEKS");float up=SuitPort.Rise(her,suit);
        List<RenderableElements.Element> Elements(Composite c)=>Resources(c).Where(r=>r.resource_type==ResourceType.RENDERABLE_INSTANCE).SelectMany(r=>r.RenderableInstance).ToList();
        string Part(Bundle b,RenderableElements.Element e)=>(b.Models.FindModelLOD(e.Model)??throw new InvalidDataException("Mesh without a part")).Name;
        var body=crew.Models.FindModel(Elements(source)[0].Model);var head=hers.Models.FindModel(Elements(taylor)[0].Model);
        var solid=Elements(taylor).Single(e=>Part(hers,e)=="COL_FEMALE").Material;      // a hit on the partner stays a hit on a player
        var model=new Models.CS2{Name="..\\CHARACTERS\\AIMP_SUIT_TAYLOR\\model0.cs2"};
        var map=new Dictionary<Models.CS2.Component.LOD.Submesh,List<(Models.CS2.Component.LOD.Submesh mesh,bool glove)>>(ReferenceEqualityComparer.Instance);var all=new List<Models.CS2.Component.LOD.Submesh>();
        void Take(Bundle from,Models.CS2 whole,Func<string,bool> wanted,bool face){
            foreach(var component in whole.Components){
                var made=new Models.CS2.Component();
                foreach(var lod in component.LODs.Where(l=>wanted(l.Name))){
                    var level=new Models.CS2.Component.LOD(lod.Name);
                    foreach(var mesh in lod.Submeshes){
                        bool gloves=!face&&lod.Name=="SPACESUIT_CLOTH"&&mesh.Material.Name=="MATERIAL #464";var list=map[mesh]=new();
                        foreach(bool glove in gloves?new[]{false,true}:new[]{false}){
                            var copy=mesh.Copy();copy.Material=target.Materials.ImportEntry(lod.Name.StartsWith("COL_")?solid:mesh.Material);
                            copy.WeightedCollision=target.Collisions.ImportEntry(mesh.WeightedCollision);copy.MorphAnimSet=target.Morphs.ImportEntry(mesh.MorphAnimSet);
                            copy.MinLODRange=0;copy.MaxLODRange=10000;if(gloves)SuitPort.Keep(copy,glove);if(face)SuitPort.Fit(copy,her,suit,up);
                            level.Submeshes.Add(copy);list.Add((copy,glove));all.Add(copy);
                        }
                    }
                    made.LODs.Add(level);
                }
                if(made.LODs.Count!=0)model.Components.Add(made);
            }
        }
        Take(crew,body,n=>!SuitPort.IsHead(n)&&!SuitPort.IsFar(n),false);Take(hers,head,SuitPort.IsHers,true);
        target.Models.Entries.Add(model);
        var dyed=new Dictionary<(Materials.Material,bool,bool),Materials.Material>();
        foreach(var look in SuitPort.Looks){
            if(look.yellow&&!target.Commands.Entries.Any(c=>c.shortGUID.AsUInt32==SuitPort.PlayerYellow))continue;
            if(target.Commands.Entries.Any(c=>c.shortGUID.AsUInt32==look.id))throw new InvalidDataException("Duplicate suit identity");
            var made=source.Copy();made.name=look.name;made.shortGUID=new ShortGuid(look.id);
            RenderableElements.Element[] Of(Bundle from,RenderableElements.Element e)=>map[e.Model].Select(m=>{var n=e.Copy();n.Model=m.mesh;
                n.Material=SuitPort.Dyed(target.Materials,m.mesh.Material,look.yellow,m.glove,dyed);n.LODs=new();target.Reds.Entries.Add(n);return n;}).ToArray();
            var from=Resources(source).ToArray();var to=Resources(made).ToArray();if(from.Length!=to.Length)throw new InvalidDataException("Suit copy changed shape");int faces=0;
            for(int i=0;i<from.Length;i++){
                if(from[i].resource_type==ResourceType.ANIMATED_MODEL){
                    var animation=from[i].AnimatedModel.Copy();SuitPort.Bind(animation,suit,mans);animation.ResourceIndex=target.Animations.Entries.Count;target.Animations.Entries.Add(animation);to[i].AnimatedModel=animation;continue;}
                if(from[i].resource_type!=ResourceType.RENDERABLE_INSTANCE)throw new InvalidDataException("Unsupported suit dependency "+from[i].resource_type);
                var part=Part(crew,from[i].RenderableInstance[0]);
                if(SuitPort.IsHead(part)){to[i].RenderableInstance=Elements(taylor).Where(e=>Part(hers,e)==part).SelectMany(e=>Of(hers,e)).ToList();++faces;}
                else to[i].RenderableInstance=from[i].RenderableInstance.SelectMany(e=>Of(crew,e)).ToList();
                if(to[i].RenderableInstance.Count==0)throw new InvalidDataException("Empty suit part "+part);
            }
            if(faces!=6)throw new InvalidDataException("Head parts of the suit");
            target.Commands.Entries.Add(made);added.Add(made);
        }
        foreach(var list in map.Values)foreach(var (mesh,glove) in list)mesh.Material=SuitPort.Dyed(target.Materials,mesh.Material,false,glove,dyed);      // the mesh by itself: the white one
        return all;
    }
    // What the DLL serves instead of the installed files (src/game/level_package_policy.h ParseManifest). Written last:
    // its closing "end" marks a complete package. Files the append left alone are not kept: the installed ones are read.
    static void WriteRuntimePackage(string output,string level,IEnumerable<(string file,string sha256,long bytes,string stockSha256,long stockBytes)> files){
        var text=new System.Text.StringBuilder($"aimp-level-package 1\nlevel {level.ToUpperInvariant()}\ndisplay TAYLOR 6D1DCF62\n");
        foreach(var f in files){
            text.Append($"file {f.file} {f.sha256} {f.bytes} {f.stockSha256} {f.stockBytes}\n");
            if(f.sha256==f.stockSha256)File.Delete(Path.Combine(output,f.file));
        }
        File.WriteAllText(Path.Combine(output,"package.txt"),text.Append("end\n").ToString());
    }
    static void AppendComposite(string path,Composite composite,EnvironmentAnimations animations,RenderableElements reds){
        var original=File.ReadAllBytes(path);
        int Word(byte[] data,int at)=>BitConverter.ToInt32(data,at);
        int[] Table(byte[] data,int offset){
            int start=checked(Word(data,offset)*4),count=Word(data,offset+4);
            if(start<28||count<0||count>1000000||start+(long)count*4>data.Length)throw new InvalidDataException("Commands table bounds");
            return Enumerable.Range(0,count).Select(i=>Word(data,start+i*4)).ToArray();
        }
        var oldParams=Table(original,12);var oldComposites=Table(original,20);
        var prefix=new byte[(original.Length+3)&~3];original.CopyTo(prefix,0);
        CommandsPAK.Write(new ShortGuid[3],new List<Composite>{composite},out var appended,animations,null!,reds,prefix);
        if(!appended.AsSpan(0,original.Length).SequenceEqual(original))throw new InvalidDataException("Serializer changed preserved commands");
        var newParams=Table(appended,prefix.Length+12);var newComposites=Table(appended,prefix.Length+20);
        if(newComposites.Length!=1)throw new InvalidDataException("Expected one appended display composite");
        var all=oldComposites.Concat(newComposites).OrderBy(offset=>BitConverter.ToUInt32(appended,checked(offset*4+16))).ToArray();
        if(all.Select(offset=>BitConverter.ToUInt32(appended,checked(offset*4+16))).Distinct().Count()!=all.Length)
            throw new InvalidDataException("Duplicate composite identity");
        using var stream=new MemoryStream();stream.Write(appended);using var writer=new BinaryWriter(stream);
        int paramStart=checked((int)stream.Position/4);foreach(var offset in oldParams.Concat(newParams))writer.Write(offset);
        int compositeStart=checked((int)stream.Position/4);foreach(var offset in all)writer.Write(offset);
        stream.Position=12;writer.Write(paramStart);writer.Write(oldParams.Length+newParams.Length);writer.Write(compositeStart);writer.Write(all.Length);
        var result=stream.ToArray();
        for(int i=0;i<original.Length;i++)if((i<12||i>=28)&&original[i]!=result[i])throw new InvalidDataException("Existing command payload modified");
        File.WriteAllBytes(path,result);
    }
}
