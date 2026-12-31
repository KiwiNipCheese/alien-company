using CATHODE;
using CATHODE.Animations;
using CATHODE.Scripting;
using CathodeLib;
using CathodeLib.ObjectExtensions;
using System.Numerics;
using Sub=CATHODE.Models.CS2.Component.LOD.Submesh;

// Nina Taylor in the player's space suit (src/game/full_player_appearance.h, suit_taylor_*). Made from this PC's own game: the suit is the
// one Marlow's crew wears (BSP_LV426_PT01, the same suit as the player's first-person one, which has no chest), the head is hers, and the
// skeleton set SPACESUIT_TAYLOR ships unused: the crew's bones with her face, 4.2 cm higher than on her own skeleton.
static class SuitPort {
    // Where the player wears the suit outside the flashback (Archetypes\NPCs\Actors\SPACESUIT_PLAYER in the level's script). Yellow: only
    // where the player's yellow suit is registered too.
    public static readonly string[] Levels={"BSP_TORRENS","ENG_TOWPLATFORM","HAB_AIRPORT","TECH_COMMS"};
    public const string Source="BSP_LV426_PT01",Skeleton="SPACESUIT_TAYLOR",Body="DisplayModel:SPACESUIT_MEEKS";
    public const uint White=0xA1405501,Yellow=0xA1405502,PlayerYellow=0x0AB26154;
    public static readonly (string name,uint id,bool yellow)[] Looks={("DisplayModel:AIMP_SUIT_TAYLOR_WHITE",White,false),("DisplayModel:AIMP_SUIT_TAYLOR_YELLOW",Yellow,true)};
    static readonly string[] HeadParts={"HEAD","MOUTH","EYE_BALL","EYE_SHADOW","EYE_LASH","EYE_BROW"};
    public static bool IsHead(string lod)=>HeadParts.Contains(lod)||lod.StartsWith("LOD_HEAD");
    public static bool IsHers(string lod)=>HeadParts.Contains(lod);
    // The far model is one picture for every colour: the near one is drawn at every distance, as hers is.
    public static bool IsFar(string lod)=>lod.StartsWith("LOD_");

    // Tints of the player's suits: white from SPACESUIT_RIPLEY_FP and the white suit in the cupboards, yellow from SPACESUIT_YELLOW_RIPLEY_FP
    // and the yellow one. By the material's name (the same in all of them) and, where one name has two parts, the crew's own tint.
    static float[]? Tint(string material,float now,bool yellow,bool glove)=>(material,yellow) switch {
        ("MATERIAL #464",false) when glove=>new[]{0.792f,0.757f,0.722f},("MATERIAL #464",true) when glove=>new[]{0.153f,0.141f,0.141f},
        ("MATERIAL #458",false)=>new[]{0.62f,0.604f,0.576f},("MATERIAL #458",true)=>new[]{0.929f,0.671f,0.267f},
        ("MATERIAL #468",false)=>new[]{0.137f,0.129f,0.118f},("MATERIAL #468",true)=>new[]{0.153f,0.106f,0.035f},
        ("MATERIAL #462",_)=>new[]{1f,1f,1f},("MATERIAL #466",_)=>new[]{0.969f,1f,0.957f},
        ("MATERIAL #500",true)=>new[]{0.553f,0.522f,0.482f},("MATERIAL #474",true)=>new[]{0.714f,0.647f,0.514f},
        ("MATERIAL #502",true) when now>0.2f=>new[]{0.196f,0.188f,0.18f},
        ("MATERIAL #486" or "MATERIAL #488" or "MATERIAL #490" or "MATERIAL #496" or "MATERIAL #498",true)=>new[]{1f,0.59f,0f},
        ("MATERIAL #496",false)=>new[]{0.761f,0.733f,0.706f},
        _=>null};
    const int TintAt=8;
    public static Materials.Material Dyed(Materials materials,Materials.Material m,bool yellow,bool glove,Dictionary<(Materials.Material,bool,bool),Materials.Material> made){
        if(m.PixelShaderConstants.Count<=TintAt+3)return m;
        var tint=Tint(m.Name,m.PixelShaderConstants[TintAt],yellow,glove);if(tint==null)return m;
        if(made.TryGetValue((m,yellow,glove),out var has))return has;
        var n=new Materials.Material{Name=m.Name,TextureReferences=m.TextureReferences,EngineConstants=m.EngineConstants,VertexShaderConstants=m.VertexShaderConstants,
            PixelShaderConstants=new(m.PixelShaderConstants),HullShaderConstants=m.HullShaderConstants,DomainShaderConstants=m.DomainShaderConstants,OfflineLightFeatures=m.OfflineLightFeatures,
            Shader=m.Shader,PhysicalMaterialIndex=m.PhysicalMaterialIndex,EnvironmentMapIndex=m.EnvironmentMapIndex,Priority=m.Priority};
        for(int i=0;i<3;i++)n.PixelShaderConstants[TintAt+i]=tint[i];
        materials.Entries.Add(n);made[(m,yellow,glove)]=n;return n;
    }

    // The points' own bone numbers become the suit's, and the mesh's bone list stays 0,1,2,...: the engine does not read that list (all 3369 skinned
    // meshes of five shipped levels have the plain one). With a translated list her mouth hung on the shoulders and stood out behind the neck
    // as a black sheet when she aimed (suit_join).
    public static void Renumber(Sub mesh,int[] to,int count){
        if(mesh.Bones.Count==0||mesh.Bones.Any(b=>b<0||b>=to.Length)||count<1||count>256||to.Any(b=>b>=count))throw new InvalidDataException("Head without its bones");
        var first=mesh.VertexFormatFull.Attributes[0];int stride=first.Sum(a=>Bytes(a.Type)),at=0,moved=0;var data=(byte[])mesh.Data.Clone();
        if((long)stride*mesh.VertexCount>data.Length)throw new InvalidDataException("Head vertex bounds");
        foreach(var a in first){if(a.Usage==Models.VertexFormat.Usage.BlendIndices){if(a.Type!=Models.VertexFormat.Type.U8_4)throw new InvalidDataException("Unexpected bone numbers");++moved;
                for(int i=0;i<mesh.VertexCount;i++)for(int k=0;k<4;k++){int p=i*stride+at+k,bone=data[p];if(bone>=mesh.Bones.Count||to[mesh.Bones[bone]]<0)throw new InvalidDataException("Head bone unknown to the suit");data[p]=(byte)to[mesh.Bones[bone]];}}
            at+=Bytes(a.Type);}
        if(moved!=1)throw new InvalidDataException("Head without bone numbers");
        mesh.Data=data;mesh.Bones=Enumerable.Range(0,count).ToList();
    }
    // Her head on the suit's bones: by the bones' names, the points up by what lies between the two rest poses.
    public static void Fit(Sub mesh,SkeletonFile hers,SkeletonFile suit,float up){
        var map=new int[hers.Count];for(int i=0;i<map.Length;i++){int bone=i;while(bone>=0&&suit.Bone(hers.Hashes[bone])<0)bone=hers.Parents[bone];map[i]=bone<0?-1:suit.Bone(hers.Hashes[bone]);}
        Renumber(mesh,map,suit.Count);
        var first=mesh.VertexFormatFull.Attributes[0];
        if(first[0].Usage!=Models.VertexFormat.Usage.Position||first[0].Type!=Models.VertexFormat.Type.S16_4N)throw new InvalidDataException("Unexpected head vertex format");
        int stride=first.Sum(a=>Bytes(a.Type));mesh.Data=(byte[])mesh.Data.Clone();
        if((long)stride*mesh.VertexCount>mesh.Data.Length)throw new InvalidDataException("Head vertex bounds");
        int by=(int)MathF.Round(up/mesh.VertexScale*32767f);
        for(int i=0;i<mesh.VertexCount;i++){int at=i*stride+2,y=BitConverter.ToInt16(mesh.Data,at)+by;if(y>short.MaxValue)throw new InvalidDataException("Head vertex range");BitConverter.TryWriteBytes(mesh.Data.AsSpan(at,2),(short)y);}
        mesh.MaxBounds=new Vector3(mesh.MaxBounds.X,mesh.MaxBounds.Y+up,mesh.MaxBounds.Z);
    }
    static int Bytes(Models.VertexFormat.Type t)=>t switch{Models.VertexFormat.Type.S16_4N=>8,Models.VertexFormat.Type.U8_4 or Models.VertexFormat.Type.U8_4N=>4,_=>throw new InvalidDataException("Unexpected vertex attribute "+t)};
    // The crew's gloves and boots are one mesh, the player's gloves have a colour of their own: the triangles of the hands, or the rest.
    public static void Keep(Sub mesh,bool gloves){
        var points=mesh.ToMesh();var keep=new List<ushort>();
        for(int i=0;i+2<points.Indices.Count;i+=3){var p=points.Vertices[points.Indices[i]];if(MathF.Abs(p.X)>0.4f&&p.Y>0.7f==gloves||(!(MathF.Abs(p.X)>0.4f&&p.Y>0.7f)&&!gloves))for(int k=0;k<3;k++)keep.Add(points.Indices[i+k]);}
        if(keep.Count==0||keep.Count==points.Indices.Count)throw new InvalidDataException("Gloves and boots are not where they were");
        int before=points.Indices.Count*2,start=IndexStart(mesh,before);var data=new byte[start+((keep.Count*2+15)&~15)];Buffer.BlockCopy(mesh.Data,0,data,0,start);
        for(int i=0;i<keep.Count;i++)BitConverter.TryWriteBytes(data.AsSpan(start+i*2,2),keep[i]);
        mesh.Data=data;mesh.IndexCount=keep.Count;
    }
    static int IndexStart(Sub mesh,int indexBytes){int start=mesh.Data.Length-((indexBytes+15)&~15);if(start<0)throw new InvalidDataException("Index bounds");return start;}

    // Rest pose of the suited Taylor as the skinning wants it. A: inverse rest in the mesh's axes (y up, facing -z); B: rest * Q * A. Both hold for
    // every bone of the shipped TAYLOR and SPACESUIT_MEEKS to 0.1 mm but the five attachment nodes on the crew's body, whose rest is the same here: copied.
    public static void Bind(EnvironmentAnimations.EnvironmentAnimation animation,SkeletonFile suit,SkeletonFile crew){
        if(animation.Matrices0.Count!=suit.Count||animation.Matrices1.Count!=suit.Count||suit.Count!=crew.Count||!suit.Hashes.SequenceEqual(crew.Hashes))throw new InvalidDataException("Suit skeleton layout");
        animation.SkeletonName=Skeleton;animation.Matrices0=new(animation.Matrices0);animation.Matrices1=new(animation.Matrices1);
        var axes=new Matrix4x4(1,0,0,0, 0,0,-1,0, 0,1,0,0, 0,0,0,1);var flip=Matrix4x4.CreateScale(1,-1,-1);int own=0;
        for(int i=0;i<suit.Count;i++){
            Matrix4x4.Invert(crew.World(i)*axes,out var was);if(Far(was,animation.Matrices0[i])>0.005f){if(Far(suit.World(i),crew.World(i))>0.001f)throw new InvalidDataException("A bone of the suit moved that has a frame of its own");continue;}
            Matrix4x4.Invert(suit.World(i)*axes,out var a);animation.Matrices0[i]=a;animation.Matrices1[i]=suit.World(i)*flip*a;own++;}
        if(own<suit.Count-8)throw new InvalidDataException("Suit rest pose is not the expected one");
    }
    static float Far(Matrix4x4 a,Matrix4x4 b){float d=0;for(int r=0;r<4;r++)for(int c=0;c<4;c++)d=MathF.Max(d,MathF.Abs(a[r,c]-b[r,c]));return d;}
    // How far her head goes up: every bone of the face says the same.
    public static float Rise(SkeletonFile hers,SkeletonFile suit){
        var up=new List<float>();for(int i=0;i<hers.Count;i++){int j=suit.Bone(hers.Hashes[i]);if(j<0)continue;var a=hers.World(i).Translation;var b=suit.World(j).Translation;if(a.Z>1.5f&&MathF.Abs(a.X)<0.14f&&MathF.Abs(a.X-b.X)<0.002f&&MathF.Abs(a.Y-b.Y)<0.002f)up.Add(b.Z-a.Z);}
        up.Sort();if(up.Count<40)throw new InvalidDataException("Face bones");float m=up[up.Count/2];if(m<0.03f||m>0.055f||up.Count(x=>MathF.Abs(x-m)<0.003f)<up.Count*8/10)throw new InvalidDataException("Head offset "+m);return m;
    }
}

// SKELE\SK\<fnv of its name>: length, a 32 bit Havok packfile, then two tables of name hashes (src/game/havok_clip.h Skeleton).
sealed class SkeletonFile {
    public int Count;public int[] Parents=null!;public uint[] Hashes=null!;Matrix4x4[] world=null!;
    public Matrix4x4 World(int bone)=>world[bone];      // z up, row vectors
    public int Bone(uint hash)=>Array.IndexOf(Hashes,hash);
    public SkeletonFile(byte[] d){
        int I(int at)=>BitConverter.ToInt32(d,at);uint U(int at)=>BitConverter.ToUInt32(d,at);
        int length=I(0),f=4,names=0,data=0;var s=new int[7];
        if(length<256||4+length>d.Length||U(f)!=0x57E0E057u)throw new InvalidDataException("Skeleton packfile");
        for(int k=0;k<3;k++){int at=f+64+48*k;var tag=System.Text.Encoding.ASCII.GetString(d,at,19).Split('\0')[0];if(tag=="__classnames__")names=I(at+20);if(tag=="__data__"){for(int j=0;j<7;j++)s[j]=I(at+20+4*j);data=s[0];}}
        var link=new Dictionary<int,int>();int skeleton=-1;
        for(int o=s[1];o+8<=s[2];o+=8)if(U(f+data+o)!=uint.MaxValue)link[I(f+data+o)]=I(f+data+o+4);
        for(int o=s[2];o+12<=s[3];o+=12)if(U(f+data+o)!=uint.MaxValue)link[I(f+data+o)]=I(f+data+o+8);
        for(int o=s[3];o+12<=s[4];o+=12)if(U(f+data+o)!=uint.MaxValue){int at=f+names+I(f+data+o+8),end=Array.IndexOf(d,(byte)0,at);if(skeleton<0&&System.Text.Encoding.ASCII.GetString(d,at,end-at)=="hkaSkeleton")skeleton=I(f+data+o);}
        if(skeleton<0)throw new InvalidDataException("No skeleton");
        Count=I(f+data+skeleton+16);if(Count<1||Count>256)throw new InvalidDataException("Skeleton bones");
        int parents=f+data+link[skeleton+12],rest=f+data+link[skeleton+36];Parents=new int[Count];world=new Matrix4x4[Count];Hashes=new uint[Count];
        for(int i=0;i<Count;i++){Parents[i]=BitConverter.ToInt16(d,parents+2*i);if(Parents[i]>=i)throw new InvalidDataException("Skeleton order");float F(int k)=>BitConverter.ToSingle(d,rest+48*i+4*k);
            var local=Matrix4x4.CreateFromQuaternion(new Quaternion(F(4),F(5),F(6),F(7)));local.Translation=new Vector3(F(0),F(1),F(2));world[i]=Parents[i]<0?local:local*world[Parents[i]];}
        int table=4+length+8+12*Count;if(I(table)!=Count)throw new InvalidDataException("Skeleton names");
        for(int i=0;i<Count;i++)Hashes[I(table+8+8*Count+4*I(table+12+8*i))]=U(table+8+8*i);
        if(Hashes.Contains(0u))throw new InvalidDataException("Skeleton names");
    }
}
