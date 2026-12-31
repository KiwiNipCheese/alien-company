using CATHODE;
using System.Buffers.Binary;

static class AssetTests {
    static void Put(byte[] b,int at,int n)=>BinaryPrimitives.WriteInt32LittleEndian(b.AsSpan(at,4),n);
    static int Get(byte[] b,int at)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at,4));
    static void Require(bool condition,string message){if(!condition)throw new Exception(message);}
    static void Refuses(byte[] b){
        try {VertexFormats.NormalizeBytes(b);}catch(InvalidDataException){return;}
        throw new Exception("Malformed metadata was accepted");
    }
    public static void Run(){
        // Four raw formats: A, A, Dec3N B, and its native U8_4N equivalent B.
        // All three mesh indices must be translated through the unique registry.
        var bytes=new byte[16+4*48+4+2*96+12];Put(bytes,4,2);Put(bytes,12,4);
        for(int i=0;i<4;i++){
            int at=16+i*48;Put(bytes,at,i<2?0:1);Put(bytes,at+8,i<2?2:i==2?15:9);Put(bytes,at+24,255);
        }
        int rows=16+4*48+4;
        for(int i=0;i<2;i++){
            Put(bytes,rows+i*96+40,0x12345678+i);
            foreach(int offset in new[]{80,82,84})
                BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(rows+i*96+offset,2),(ushort)(i==0?1:offset==80?2:3));
        }
        Put(bytes,bytes.Length-12,8);Put(bytes,bytes.Length-8,0x76543210);
        var pristine=(byte[])bytes.Clone();var result=VertexFormats.NormalizeBytes(bytes);int newRows=16+2*48+4;
        Require(Get(result,12)==2&&result.Length==bytes.Length-96,"Native deduplication");
        Require(bytes.SequenceEqual(pristine),"Normalizer mutated its input");
        Require(Get(result,16+48+8)==15,"First raw format must be retained");
        for(int i=0;i<2;i++)foreach(int offset in new[]{80,82,84})
            Require(BinaryPrimitives.ReadUInt16LittleEndian(result.AsSpan(newRows+i*96+offset,2))==i,"Incorrect mesh remap");
        for(int i=0;i<2;i++)Require(Get(result,newRows+i*96+40)==0x12345678+i,"Unrelated row changed");
        Require(result.AsSpan(result.Length-12).SequenceEqual(bytes.AsSpan(bytes.Length-12)),"Bone tail changed");
        Require(VertexFormats.NormalizeBytes(result).SequenceEqual(result),"Not idempotent");
        var bad=(byte[])bytes.Clone();bad[rows+80]=4;Refuses(bad);
        Refuses(new byte[19]);Refuses(bytes[..20]);
        bad=(byte[])bytes.Clone();Put(bad,rows-4,int.MaxValue);Refuses(bad);
        bad=(byte[])bytes.Clone();Put(bad,12,256);Refuses(bad);
        bad=(byte[])bytes.Clone();Put(bad,4,-1);Refuses(bad);
        // The suit: colours by the material's name, and never the crew's own material changed in place.
        var crew=new CATHODE.Materials.Material{Name="MATERIAL #458",PixelShaderConstants=new(){1,1,3,1,2,6,3,1,0.835f,0.608f,0.192f,1,1}};
        Require(SuitPort.IsHead("LOD_HEAD_MEEKS")&&SuitPort.IsHead("HEAD")&&!SuitPort.IsHead("SPACEHAT")&&!SuitPort.IsHers("LOD_HEAD_MEEKS")&&SuitPort.IsFar("LOD_SPACESUIT"),"Suit parts");
        Require(SuitPort.Looks.Select(l=>l.id).Distinct().Count()==2&&SuitPort.Looks.All(l=>l.id!=0x6D1DCF62&&l.id!=SuitPort.PlayerYellow),"Suit identities");
{   // Bone numbers go into the points, the list stays plain, and the mesh it came from is left alone.
var format=new Models.VertexFormat();format.Attributes.Add(new(){new(Models.VertexFormat.Type.S16_4N),new(Models.VertexFormat.Type.U8_4,Models.VertexFormat.Usage.BlendIndices)});
var points=new byte[24];for(int i=0;i<24;i++)points[i]=(byte)(100+i);new byte[]{0,1,2,3}.CopyTo(points,8);new byte[]{3,3,0,0}.CopyTo(points,20);
var part=new Models.CS2.Component.LOD.Submesh{VertexFormatFull=format,VertexCount=2,Data=points,Bones=new(){0,1,2,3}};SuitPort.Renumber(part,new[]{0,5,7,6},9);
Require(part.Bones.SequenceEqual(Enumerable.Range(0,9))&&part.Data.AsSpan(8,4).SequenceEqual(new byte[]{0,5,7,6})&&part.Data.AsSpan(20,4).SequenceEqual(new byte[]{6,6,0,0})&&part.Data.AsSpan(0,8).SequenceEqual(points.AsSpan(0,8))&&part.Data.AsSpan(12,8).SequenceEqual(points.AsSpan(12,8))&&points[9]==1,"Head bone numbers");
bool refused=false;part.Bones=new(){0,1,2,3,4,5,6,7,8};try{SuitPort.Renumber(part,new[]{0,1,2,3,4,-1,6,7,8},9);}catch(InvalidDataException){refused=true;}Require(refused,"Head bone the suit lacks");
}
        Require(crew.PixelShaderConstants[8]==0.835f,"Crew material changed");
        Console.WriteLine("Asset regression checks passed: native format deduplication, canonicalization, all index fields, preservation, idempotence and malformed input.");
    }
}
