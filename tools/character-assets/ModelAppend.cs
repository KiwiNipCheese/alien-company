using System.Buffers.Binary;

// Append only selected new meshes; retain ALL original metadata/geometry,
// including rows CathodeLib does not reconstruct into its model object graph.
static class ModelAppend {
    static int LE(byte[] b,int p)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(p,4));
    static int BE(byte[] b,int p)=>BinaryPrimitives.ReadInt32BigEndian(b.AsSpan(p,4));
    static void Set(byte[] b,int p,int n)=>BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(p,4),n);
    static void SetBE(byte[] b,int p,int n)=>BinaryPrimitives.WriteInt32BigEndian(b.AsSpan(p,4),n);
    record Layout(int Count,int Formats,int Strings,int StringBytes,int Rows,int Bones,int BoneBytes);
    static Layout Parse(byte[] b){
        int count=LE(b,4),formats=LE(b,12),at=16;
        if(count<1||count>1000000||formats<1||formats>10000)throw new InvalidDataException("Model bounds");
        for(int i=0;i<formats;i++){int entries=0;while(true){int kind=LE(b,at);at=checked(at+24);if(++entries>1024)throw new InvalidDataException("Vertex format bounds");if(kind==255)break;}}
        int length=LE(b,at),strings=at+4,rows=checked(strings+length),bones=checked(rows+96*count+4);
        int boneBytes=LE(b,bones-4);
        if(length<0||boneBytes<0||bones+(long)boneBytes>b.Length)throw new InvalidDataException("Model table bounds");
        return new(count,formats,strings,length,rows,bones,boneBytes);
    }
    public static void Run(string originalDir,string stageDir,int[] selected,int expected=36){
        var bin="RENDERABLE/MODELS_LEVEL.BIN";var pak="RENDERABLE/LEVEL_MODELS.PAK";
        var old=File.ReadAllBytes(Path.Combine(originalDir,bin));var added=File.ReadAllBytes(Path.Combine(stageDir,bin));
        var a=Parse(old);var b=Parse(added);
        if(selected.Length!=expected||selected.Distinct().Count()!=expected||selected.Any(i=>i<0||i>=b.Count))throw new InvalidDataException("Taylor mesh selection");
        var map=selected.Select((index,i)=>(index,value:a.Count+i)).ToDictionary(x=>x.index,x=>x.value);
        int Remap(int index)=>index==-1?-1:map.TryGetValue(index,out int value)?value:throw new InvalidDataException("Taylor model references outside selected model");
        using var stream=new MemoryStream();using var writer=new BinaryWriter(stream);
        var header=old[..16];Set(header,4,a.Count+selected.Length);Set(header,12,a.Formats+b.Formats);writer.Write(header);
        writer.Write(old,16,a.Strings-20);writer.Write(added,16,b.Strings-20);
        long lengthAt=stream.Position;writer.Write(0);long stringsAt=stream.Position;
        writer.Write(old,a.Strings,a.StringBytes);writer.Write(added,b.Strings,b.StringBytes);
        while(stream.Position%16!=0)writer.Write((byte)0);
        long rowsAt=stream.Position;stream.Position=lengthAt;writer.Write(checked((int)(rowsAt-stringsAt)));stream.Position=rowsAt;
        writer.Write(old,a.Rows,a.Count*96);
        foreach(int index in selected){
            var row=added.AsSpan(b.Rows+index*96,96).ToArray();
            Set(row,0,checked(LE(row,0)+a.StringBytes));Set(row,8,checked(LE(row,8)+a.StringBytes));
            Set(row,48,Remap(LE(row,48)));Set(row,52,Remap(LE(row,52)));Set(row,76,checked(LE(row,76)+a.BoneBytes));
            foreach(int offset in new[]{80,82,84}){ushort value=BinaryPrimitives.ReadUInt16LittleEndian(row.AsSpan(offset,2));
                if(value!=ushort.MaxValue)BinaryPrimitives.WriteUInt16LittleEndian(row.AsSpan(offset,2),checked((ushort)(value+a.Formats)));}
            writer.Write(row);
        }
        writer.Write(checked(a.BoneBytes+b.BoneBytes));writer.Write(old,a.Bones,a.BoneBytes);writer.Write(added,b.Bones,b.BoneBytes);
        var result=stream.ToArray();var merged=Parse(result);
        if(!result.AsSpan(merged.Rows,a.Count*96).SequenceEqual(old.AsSpan(a.Rows,a.Count*96))||
           !result.AsSpan(merged.Bones,a.BoneBytes).SequenceEqual(old.AsSpan(a.Bones,a.BoneBytes)))throw new InvalidDataException("Old model metadata changed");
        MergePak(Path.Combine(originalDir,pak),Path.Combine(stageDir,pak),map,a.Count,selected.Length);
        File.WriteAllBytes(Path.Combine(stageDir,bin),result);
        VertexFormats.Normalize(Path.Combine(stageDir,bin));
        // Reject maps whose old indices would move during native canonicalization.
        // Preserving raw rows before this pass alone did not prove preservation.
        var normalized=File.ReadAllBytes(Path.Combine(stageDir,bin));var final=Parse(normalized);
        if(!normalized.AsSpan(final.Rows,a.Count*96).SequenceEqual(old.AsSpan(a.Rows,a.Count*96))||
           !normalized.AsSpan(final.Bones,a.BoneBytes).SequenceEqual(old.AsSpan(a.Bones,a.BoneBytes)))
            throw new InvalidDataException("Vertex-format normalization changed existing model metadata");
        var redsPath="WORLD/REDS.BIN";var oldReds=File.ReadAllBytes(Path.Combine(originalDir,redsPath));var reds=File.ReadAllBytes(Path.Combine(stageDir,redsPath));
        int oldCount=LE(oldReds,0),count=LE(reds,0);
        if(oldReds.Length!=4+oldCount*23||reds.Length!=4+count*23||count<oldCount)throw new InvalidDataException("REDS append bounds");
        oldReds.AsSpan(4).CopyTo(reds.AsSpan(4));
        for(int i=oldCount;i<count;i++)Set(reds,4+i*23+4,Remap(LE(reds,4+i*23+4)));
        File.WriteAllBytes(Path.Combine(stageDir,redsPath),reds);
    }
    static void MergePak(string oldPath,string addedPath,Dictionary<int,int> map,int oldCount,int addedCount){
        var old=File.ReadAllBytes(oldPath);var added=File.ReadAllBytes(addedPath);
        int aCount=BE(old,16),bCount=BE(added,16),aStart=checked(32+aCount*48),bStart=checked(32+bCount*48);
        if(aCount!=oldCount||bCount<addedCount)throw new InvalidDataException("PAK count mismatch");
        var headers=new List<byte[]>();var padding=new List<byte[]>();using var payload=new MemoryStream();
        payload.Write(old,aStart,old.Length-aStart);int nativeComponents=0;
        for(int i=0;i<aCount;i++){
            var h=old.AsSpan(32+i*48,48).ToArray();if(BE(h,32)==-1)padding.Add(h);else{headers.Add(h);nativeComponents++;}
        }
        if(nativeComponents!=BE(old,12))throw new InvalidDataException("Original PAK component count");
        var seen=new HashSet<int>();int appendedComponents=0;
        for(int i=0;i<bCount;i++){
            var h=added.AsSpan(32+i*48,48).ToArray();int first=BE(h,32);if(!map.ContainsKey(first))continue;
            int length=BE(h,8),offset=BE(h,16);var chunk=added.AsSpan(checked(bStart+offset),length).ToArray();
            int submeshes=BE(chunk,4);if(submeshes<1||24+submeshes*16>chunk.Length)throw new InvalidDataException("PAK component bounds");
            SetBE(chunk,0,map[BE(chunk,0)]);
            for(int j=0;j<submeshes;j++){int at=24+j*16,index=BE(chunk,at);if(!seen.Add(index)||!map.ContainsKey(index))throw new InvalidDataException("Unexpected/duplicate Taylor payload");SetBE(chunk,at,map[index]);}
            SetBE(h,32,map[first]);SetBE(h,16,checked((int)payload.Position));headers.Add(h);payload.Write(chunk);appendedComponents++;
        }
        if(seen.Count!=map.Count)throw new InvalidDataException("Missing Taylor geometry payload");
        var blank=new byte[48];SetBE(blank,8,-1);SetBE(blank,12,-1);SetBE(blank,16,-1);SetBE(blank,32,-1);blank[25]=1;blank[26]=1;
        headers.AddRange(padding);while(headers.Count<aCount+addedCount)headers.Add(blank);
        if(headers.Count!=aCount+addedCount)throw new InvalidDataException("PAK header count");
        using var stream=new MemoryStream();var header=old[..32];SetBE(header,12,nativeComponents+appendedComponents);SetBE(header,16,aCount+addedCount);
        stream.Write(header);foreach(var h in headers)stream.Write(h);payload.Position=0;payload.CopyTo(stream);
        var result=stream.ToArray();if(!result.AsSpan(32+headers.Count*48,old.Length-aStart).SequenceEqual(old.AsSpan(aStart)))throw new InvalidDataException("Original geometry modified");
        File.WriteAllBytes(addedPath,result);
    }
}
