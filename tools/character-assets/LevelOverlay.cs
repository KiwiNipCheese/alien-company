using System.Buffers.Binary;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

// A packaged file as pieces: ranges of the installed file it was made from, and the bytes that are in neither (the appended model,
// rewritten tables). The DLL puts the file together as the game reads it (src/game/level_overlay.h), so a level package holds
// the added model instead of a second copy of the level.
//   "AIMPOVL1" | u64 bytes | u64 installedBytes | u32 pieces | u32 0 | pieces x { u64 at, u64 from, u32 length, u32 own } | own bytes
// Pieces are in file order without gaps; own = 1: `from` counts from the start of the own bytes, else from the start of the installed file.
static class LevelOverlay {
    public const string Magic="AIMPOVL1";public const int HeaderBytes=32,PieceBytes=24;
    const int Block=512,MinMatch=512;const ulong Prime=1099511628211UL;
    record struct Piece(long At,long From,long Length,bool Own);
    static ulong Hash(byte[] d,long at){ulong h=0;for(int i=0;i<Block;++i)h=unchecked(h*Prime+d[at+i]+1);return h;}
    static long Same(byte[] a,long i,byte[] b,long j){
        long n=Math.Min(a.LongLength-i,b.LongLength-j),k=0;
        while(k<n){int step=(int)Math.Min(1<<20,n-k);int same=a.AsSpan((int)(i+k),step).CommonPrefixLength(b.AsSpan((int)(j+k),step));k+=same;if(same<step)break;}
        return k;
    }
    static List<Piece> Pieces(byte[] target,byte[] source){
        var index=new Dictionary<ulong,long>();for(long at=0;at+Block<=source.LongLength;at+=Block)index.TryAdd(Hash(source,at),at);
        ulong top=1;for(int i=1;i<Block;++i)top=unchecked(top*Prime);
        var pieces=new List<Piece>();long done=0,p=0,shift=0;bool rolling=false;ulong h=0;
        while(p+Block<=target.LongLength){
            // The last shift first: what follows a piece usually moved by as much.
            long from=p-shift,length=from>=0&&from<source.LongLength&&target[p]==source[from]?Same(target,p,source,from):0;
            if(length<MinMatch){
                if(!rolling){h=Hash(target,p);rolling=true;}
                length=0;if(index.TryGetValue(h,out var hit)){from=hit;length=Same(target,p,source,from);}
            }
            if(length<MinMatch){h=p+Block<target.LongLength?unchecked((h-(ulong)(target[p]+1)*top)*Prime+target[p+Block]+1):0;++p;continue;}
            while(p>done&&from>0&&target[p-1]==source[from-1]){--p;--from;++length;}
            if(p>done)pieces.Add(new(done,0,p-done,true));
            pieces.Add(new(p,from,length,false));p+=length;done=p;shift=p-(from+length);rolling=false;
        }
        if(done<target.LongLength)pieces.Add(new(done,0,target.LongLength-done,true));
        return pieces;
    }
    // Writes `overlay`; throws unless putting it together again gives exactly `target`.
    public static long Write(string target,string source,string overlay){
        var t=File.ReadAllBytes(target);var s=File.ReadAllBytes(source);var pieces=new List<Piece>();
        foreach(var p in Pieces(t,s))for(long o=0;o<p.Length;o+=1L<<30)pieces.Add(p with{At=p.At+o,From=p.From+o,Length=Math.Min(p.Length-o,1L<<30)});
        using(var file=new FileStream(overlay,FileMode.CreateNew,FileAccess.Write)){
            var head=new byte[HeaderBytes+pieces.Count*PieceBytes];System.Text.Encoding.ASCII.GetBytes(Magic).CopyTo(head,0);
            BinaryPrimitives.WriteInt64LittleEndian(head.AsSpan(8),t.LongLength);BinaryPrimitives.WriteInt64LittleEndian(head.AsSpan(16),s.LongLength);
            BinaryPrimitives.WriteInt32LittleEndian(head.AsSpan(24),pieces.Count);long own=0;
            for(int i=0;i<pieces.Count;++i){var p=pieces[i];var at=head.AsSpan(HeaderBytes+i*PieceBytes);
                BinaryPrimitives.WriteInt64LittleEndian(at,p.At);BinaryPrimitives.WriteInt64LittleEndian(at[8..],p.Own?own:p.From);
                BinaryPrimitives.WriteInt32LittleEndian(at[16..],(int)p.Length);BinaryPrimitives.WriteInt32LittleEndian(at[20..],p.Own?1:0);if(p.Own)own+=p.Length;}
            file.Write(head);foreach(var p in pieces)if(p.Own)file.Write(t,(int)p.At,(int)p.Length);
        }
        if(!SHA256.HashData(Join(overlay,s)).AsSpan().SequenceEqual(SHA256.HashData(t))){File.Delete(overlay);throw new InvalidDataException("overlay does not give the file back: "+target);}
        return new FileInfo(overlay).Length;
    }
    public static byte[] Join(string overlay,byte[] source){
        var o=File.ReadAllBytes(overlay);var result=new byte[BinaryPrimitives.ReadInt64LittleEndian(o.AsSpan(8))];int count=BinaryPrimitives.ReadInt32LittleEndian(o.AsSpan(24));
        long own=HeaderBytes+(long)count*PieceBytes,next=0;
        for(int i=0;i<count;++i){var at=o.AsSpan(HeaderBytes+i*PieceBytes);long to=BinaryPrimitives.ReadInt64LittleEndian(at),from=BinaryPrimitives.ReadInt64LittleEndian(at[8..]);
            int length=BinaryPrimitives.ReadInt32LittleEndian(at[16..]);bool mine=BinaryPrimitives.ReadInt32LittleEndian(at[20..])==1;
            if(to!=next)throw new InvalidDataException("overlay has a gap");next+=length;Array.Copy(mine?o:source,mine?own+from:from,result,to,length);}
        if(next!=result.LongLength)throw new InvalidDataException("overlay is short");return result;
    }
    // Offline measurement: what the packages below `packages` would take as overlays. Writes into `output`.
    public static void Measure(string game,string packages,string output){
        long all=0,full=0;
        foreach(var dir in Directory.GetDirectories(packages)){
            var level=Path.GetFileName(dir);long level_=0,before=0;int pieces=0;var watch=System.Diagnostics.Stopwatch.StartNew();
            foreach(var name in Port.Files){var file=Path.Combine(dir,name);if(!File.Exists(file))continue;
                var to=Path.Combine(output,level,name+".ovl");Directory.CreateDirectory(Path.GetDirectoryName(to)!);
                level_+=Write(file,Path.Combine(game,"DATA","ENV","PRODUCTION",level,name),to);before+=new FileInfo(file).Length;
                using var f=File.OpenRead(to);var h=new byte[32];f.ReadExactly(h);pieces+=BinaryPrimitives.ReadInt32LittleEndian(h.AsSpan(24));}
            all+=level_;full+=before;Console.WriteLine($"{level}: {before/1048576.0:F0} MB -> {level_/1048576.0:F1} MB, {pieces} pieces, {watch.Elapsed.TotalSeconds:F0} s");
        }
        Console.WriteLine($"all: {full/1048576.0:F0} MB -> {all/1048576.0:F0} MB");
    }
}