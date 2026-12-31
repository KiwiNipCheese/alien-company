using System.Buffers.Binary;

// Native RVA5A5DC0 inserts formats through a deduplicating registry, then
// RVA5AA650 interprets mesh indices against that UNIQUE list. A concatenated
// table with duplicate formats therefore produces null format handles.
static class VertexFormats {
    static int Read(byte[] b,int at)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at,4));
    public static void Normalize(string path){
        var bytes=File.ReadAllBytes(path);var result=NormalizeBytes(bytes);
        File.WriteAllBytes(path,result);
        Console.WriteLine($"Native unique vertex formats: {Read(bytes,12)} -> {Read(result,12)}");
    }
    internal static byte[] NormalizeBytes(byte[] bytes){
        if(bytes.Length<20)throw new InvalidDataException("Truncated model header");
        int count=Read(bytes,12),at=16;
        if(count<0||count>255)throw new InvalidDataException("Native vertex-format limit");
        var unique=new List<byte[]>();var indices=new Dictionary<string,int>();var map=new int[count];
        for(int i=0;i<count;i++){
            int start=at,entries=0;
            do {if(at+24>bytes.Length||++entries>1024)throw new InvalidDataException("Format bounds");at+=24;}while(Read(bytes,at-24)!=255);
            var format=bytes.AsSpan(start,at-start).ToArray();var canonical=(byte[])format.Clone();
            // Verified native registration canonicalizes Dec3N to U8_4N before
            // comparing all 24 bytes of each descriptor, including terminator.
            for(int p=0;p<canonical.Length-24;p+=24)if(Read(canonical,p+8)==15)
                BinaryPrimitives.WriteInt32LittleEndian(canonical.AsSpan(p+8,4),9);
            string key=Convert.ToHexString(canonical);
            if(!indices.TryGetValue(key,out int index)){index=unique.Count;indices.Add(key,index);unique.Add(format);}
            map[i]=index;
        }
        if(at>bytes.Length-4)throw new InvalidDataException("Missing string table");
        int stringBytes=Read(bytes,at),meshes=Read(bytes,4);
        long rowStart=at+4L+stringBytes;
        if(stringBytes<0||meshes<0||meshes>=65536||rowStart+(long)meshes*96>bytes.Length)throw new InvalidDataException("Mesh bounds");
        int rows=(int)rowStart;
        var tail=bytes.AsSpan(at).ToArray();int relativeRows=rows-at;
        for(int i=0;i<meshes;i++)foreach(int offset in new[]{80,82,84}){
            var field=tail.AsSpan(relativeRows+i*96+offset,2);int old=BinaryPrimitives.ReadUInt16LittleEndian(field);
            if(old>=count)throw new InvalidDataException("Mesh references missing vertex format");
            BinaryPrimitives.WriteUInt16LittleEndian(field,checked((ushort)map[old]));
        }
        using var stream=new MemoryStream();var header=bytes[..16];BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(12,4),unique.Count);
        stream.Write(header);foreach(var format in unique)stream.Write(format);stream.Write(tail);
        return stream.ToArray();
    }
}
