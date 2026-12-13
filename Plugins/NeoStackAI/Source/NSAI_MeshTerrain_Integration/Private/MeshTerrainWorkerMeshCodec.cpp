#include "MeshTerrainWorkerMeshCodec.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "DynamicMesh/DynamicMeshAttributeSet.h"
namespace NSAIMeshTerrainWorkerMesh
{
namespace
{
constexpr uint32 Magic=0x314D574E,Version=1,MaxV=65536,MaxT=131072,MaxE=393216,MaxBytes=64*1024*1024;
struct FWire
{
 TArray<uint8> Data;const TArray<uint8>* Input=nullptr;uint64 Offset=0;bool OK=true;
 explicit FWire(const TArray<uint8>* In=nullptr):Input(In){}
 bool Room(uint64 N){return OK=OK&&N<=MaxBytes&&(Input?Offset+N<=uint64(Input->Num()):uint64(Data.Num())+N<=MaxBytes);}
 template<class T> void Bits(T& Value)
 {
  static_assert(sizeof(T)==4||sizeof(T)==8);if(!Room(sizeof(T)))return;uint64 Bits=0;
  if(Input){for(uint32 I=0;I<sizeof(T);++I)Bits|=uint64((*Input)[Offset++])<<(8*I);FMemory::Memcpy(&Value,&Bits,sizeof(T));}
  else{FMemory::Memcpy(&Bits,&Value,sizeof(T));for(uint32 I=0;I<sizeof(T);++I)Data.Add(uint8(Bits>>(8*I)));}
 }
 void U(uint32& V){Bits(V);}void I(int32& V){Bits(V);}
 void F(float& V){Bits(V);OK=OK&&FMath::IsFinite(V);}void D(double& V){Bits(V);OK=OK&&FMath::IsFinite(V);}
 template<class V>void Vector(V& Value,int32 N){for(int32 I=0;I<N;++I){if constexpr(sizeof(Value[I])==4)F(Value[I]);else D(Value[I]);}}
 void Name(FName& Value)
 {
  FString S=Value.ToString();FTCHARToUTF8 UTF8(*S);uint32 N=Input?0:uint32(UTF8.Length());U(N);if(!OK||N>512||!Room(N)){OK=false;return;}
  if(Input){TArray<ANSICHAR> Bytes;Bytes.SetNumUninitialized(N+1);for(uint32 I=0;I<N;++I){Bytes[I]=ANSICHAR((*Input)[Offset++]);if(!Bytes[I])OK=false;}Bytes[N]=0;FUTF8ToTCHAR Text(Bytes.GetData(),N);S=FString(Text.Length(),Text.Get());FTCHARToUTF8 Roundtrip(*S);if(uint32(Roundtrip.Length())!=N||FMemory::Memcmp(Roundtrip.Get(),Bytes.GetData(),N)!=0)OK=false;if(OK)Value=FName(*S);}
  else for(uint32 I=0;I<N;++I)Data.Add(uint8(UTF8.Get()[I]));
 }
};
// InsertTriangle looks up each edge by scanning vertex adjacency. Bound that
// work as well as counts: a high-valence star otherwise costs quadratic time.
bool ChargeTriangle(const UE::Geometry::FIndex3i& T,TArray<uint32>& References,uint64& Work)
{
 for(int K=0;K<3;++K)if(T[K]<0||T[K]>=References.Num())return false;
 Work+=6+2*(uint64(References[T.A])+References[T.B]+References[T.C]);
 if(Work>20000000)return false;
 for(int K=0;K<3;++K)if(++References[T[K]]>=65534)return false;
 return true;
}
bool Supported(const UE::Geometry::FDynamicMesh3& M)
{
 if(M.MaxVertexID()>int32(MaxV)||M.MaxTriangleID()>int32(MaxT)||M.MaxEdgeID()>int32(MaxE))return false;
 TArray<uint32> References;References.SetNumZeroed(M.MaxVertexID());uint64 Work=0;
 for(int32 T:M.TriangleIndicesItr()){const auto Tri=M.GetTriangle(T);for(int K=0;K<3;++K)if(!M.IsVertex(Tri[K]))return false;if(!ChargeTriangle(Tri,References,Work))return false;}
 if(const auto* A=M.Attributes())
 {
  // Native internal triangle labels are stored outside attached attributes.
  // This wire version has no label payload; never silently discard them.
  PRAGMA_DISABLE_DEPRECATION_WARNINGS
  const bool HasTriangleLabels=!A->GetTriangleLabelAttributes().IsEmpty();
  PRAGMA_ENABLE_DEPRECATION_WARNINGS
  if(HasTriangleLabels)return false;
  if(A->NumUVLayers()>8||A->NumNormalLayers()>3||A->NumWeightLayers()>128||A->NumPolygroupLayers()>128||!A->GetAttachedAttributes().IsEmpty()||!A->GetSkinWeightsAttributes().IsEmpty()||!A->GetMorphTargetAttributes().IsEmpty()||A->HasBones()||A->GetBoneParentIndices()||A->GetBonePoses()||A->GetBoneColors()||A->NumSculptLayers()!=0)return false;
  if(uint64(M.MaxVertexID())*A->NumWeightLayers()*4+uint64(M.MaxTriangleID())*A->NumPolygroupLayers()*4>MaxBytes)return false;
  for(int L=0;L<A->NumUVLayers();++L)if(A->GetUVLayer(L)->MaxElementID()>int32(MaxE))return false;
  for(int L=0;L<A->NumNormalLayers();++L)if(A->GetNormalLayer(L)->MaxElementID()>int32(MaxE))return false;
  if(A->HasPrimaryColors()&&A->PrimaryColors()->MaxElementID()>int32(MaxE))return false;
  TSet<FName> Names;for(int L=0;L<A->NumWeightLayers();++L){FName Name=A->GetWeightLayer(L)->GetName();if(Name.IsNone()||Names.Contains(Name))return false;Names.Add(Name);}
  Names.Reset();for(int L=0;L<A->NumPolygroupLayers();++L){FName Name=A->GetPolygroupLayer(L)->GetName();if(Name.IsNone()||Names.Contains(Name))return false;Names.Add(Name);}
 }
 return true;
}
template<class Overlay>bool WriteOverlay(FWire& W,const UE::Geometry::FDynamicMesh3& M,const Overlay* O,int32 Dim)
{
 if(O->MaxElementID()>int32(MaxE))return false;uint32 Count=O->ElementCount();W.U(Count);
 for(int32 Id:O->ElementIndicesItr()){int32 Parent=O->GetParentVertex(Id);W.I(Id);W.I(Parent);auto Value=O->GetElement(Id);W.Vector(Value,Dim);if(Parent!=-1&&!M.IsVertex(Parent))return false;}
 for(int32 T:M.TriangleIndicesItr()){uint32 Set=O->IsSetTriangle(T)?1:0;W.U(Set);if(Set){auto Tri=O->GetTriangle(T);for(int K=0;K<3;++K)W.I(Tri[K]);}}
 return W.OK;
}
template<class Overlay>bool ReadOverlay(FWire& R,UE::Geometry::FDynamicMesh3& M,Overlay* O,int32 Dim)
{
 using namespace UE::Geometry;
 uint32 Count=0;R.U(Count);if(!R.OK||Count>MaxE||!R.Room(uint64(Count)*(8+4*Dim)))return false;
 int32 Last=-1;
 for(uint32 I=0;I<Count;++I){int32 Id=-1,Parent=-1;R.I(Id);R.I(Parent);float Values[4]={};for(int K=0;K<Dim;++K)R.F(Values[K]);if(!R.OK||Id<=Last||Id>=int32(MaxE)||(Parent!=-1&&!M.IsVertex(Parent)))return false;Last=Id;if(O->InsertElement(Id,Values)!=EMeshResult::Ok)return false;O->SetParentVertex(Id,Parent);}
 TArray<uint32> References;References.SetNumZeroed(O->MaxElementID());
 for(int32 T:M.TriangleIndicesItr())
 {
  uint32 Set=0;R.U(Set);if(!R.OK||Set>1)return false;if(!Set)continue;FIndex3i E;for(int K=0;K<3;++K)R.I(E[K]);if(!R.OK||E.A==E.B||E.B==E.C||E.A==E.C)return false;const auto V=M.GetTriangle(T);
  for(int K=0;K<3;++K)if(!O->IsElement(E[K])||O->GetParentVertex(E[K])!=V[K]||++References[E[K]]>=65534)return false;
  if(O->SetTriangle(T,E,false)!=EMeshResult::Ok)return false;
 }
 return R.OK;
}
}
bool Encode(const UE::Geometry::FDynamicMesh3& M,TArray<uint8>& Out,FString& Error)
{
 using namespace UE::Geometry;
 Error.Reset();auto Fail=[&](){Error=TEXT("Worker mesh encode rejected unsupported, nonfinite, invalid or oversized mesh");return false;};
 if(!Supported(M)||!M.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly))return Fail();
 FWire W;uint32 Tag=Magic,V=Version,Flags=(M.HasVertexNormals()?1:0)|(M.HasVertexColors()?2:0)|(M.HasVertexUVs()?4:0)|(M.HasTriangleGroups()?8:0)|(M.HasAttributes()?16:0),NV=M.VertexCount(),NT=M.TriangleCount();W.U(Tag);W.U(V);W.U(Flags);W.U(NV);W.U(NT);
 for(int32 Id:M.VertexIndicesItr()){W.I(Id);auto P=M.GetVertex(Id);W.Vector(P,3);if(Flags&1){auto N=M.GetVertexNormal(Id);W.Vector(N,3);}if(Flags&2){auto C=M.GetVertexColor(Id);W.Vector(C,3);}if(Flags&4){auto UV=M.GetVertexUV(Id);W.Vector(UV,2);}}
 for(int32 Id:M.TriangleIndicesItr()){W.I(Id);auto T=M.GetTriangle(Id);for(int K=0;K<3;++K)W.I(T[K]);if(Flags&8){int32 G=M.GetTriangleGroup(Id);if(G==MAX_int32)return Fail();W.I(G);}}
 if(const auto* A=M.Attributes())
 {
  uint32 NU=A->NumUVLayers(),NN=A->NumNormalLayers(),NW=A->NumWeightLayers(),NP=A->NumPolygroupLayers(),AF=(A->HasPrimaryColors()?1:0)|(A->HasMaterialID()?2:0);W.U(NU);W.U(NN);W.U(NW);W.U(NP);W.U(AF);
  for(uint32 L=0;L<NU;++L)if(!WriteOverlay(W,M,A->GetUVLayer(L),2))return Fail();for(uint32 L=0;L<NN;++L)if(!WriteOverlay(W,M,A->GetNormalLayer(L),3))return Fail();if((AF&1)&&!WriteOverlay(W,M,A->PrimaryColors(),4))return Fail();
  if(AF&2)for(int32 T:M.TriangleIndicesItr()){int32 Material=A->GetMaterialID()->GetValue(T);W.I(Material);}
  for(uint32 L=0;L<NW;++L){auto* Layer=A->GetWeightLayer(L);FName Name=Layer->GetName();W.Name(Name);for(int32 Id:M.VertexIndicesItr()){float Value=0;Layer->GetValue(Id,&Value);W.F(Value);}}
  for(uint32 L=0;L<NP;++L){auto* Layer=A->GetPolygroupLayer(L);FName Name=Layer->GetName();W.Name(Name);for(int32 Id:M.TriangleIndicesItr()){int32 Value=Layer->GetValue(Id);W.I(Value);}}
 }
 if(!W.OK)return Fail();Out=MoveTemp(W.Data);return true;
}
bool Decode(const TArray<uint8>& Bytes,UE::Geometry::FDynamicMesh3& Out,FString& Error)
{
 using namespace UE::Geometry;
 Error.Reset();auto Fail=[&](){Error=TEXT("Worker mesh decode rejected malformed, unsupported, nonfinite or oversized payload");return false;};
 if(Bytes.Num()<20||Bytes.Num()>int32(MaxBytes))return Fail();FWire R(&Bytes);uint32 Tag=0,V=0,Flags=0,NV=0,NT=0;R.U(Tag);R.U(V);R.U(Flags);R.U(NV);R.U(NT);
 if(!R.OK||Tag!=Magic||V!=Version||Flags>31||NV>MaxV||NT>MaxT||!R.Room(uint64(NV)*(28+((Flags&1)?12:0)+((Flags&2)?12:0)+((Flags&4)?8:0))+uint64(NT)*((Flags&8)?20:16)))return Fail();
 FDynamicMesh3 M;if(Flags&1)M.EnableVertexNormals(FVector3f::UnitY());if(Flags&2)M.EnableVertexColors(FVector3f::One());if(Flags&4)M.EnableVertexUVs(FVector2f::Zero());if(Flags&8)M.EnableTriangleGroups();
 int32 Last=-1;
 for(uint32 I=0;I<NV;++I){int32 Id=-1;R.I(Id);FVertexInfo Info;R.Vector(Info.Position,3);Info.bHaveN=bool(Flags&1);Info.bHaveC=bool(Flags&2);Info.bHaveUV=bool(Flags&4);if(Flags&1)R.Vector(Info.Normal,3);if(Flags&2)R.Vector(Info.Color,3);if(Flags&4)R.Vector(Info.UV,2);if(!R.OK||Id<=Last||Id>=int32(MaxV))return Fail();Last=Id;if(M.InsertVertex(Id,Info)!=EMeshResult::Ok)return Fail();}
 TArray<uint32> VertexReferences;VertexReferences.SetNumZeroed(M.MaxVertexID());uint64 EdgeScanWork=0;
 Last=-1;for(uint32 I=0;I<NT;++I){int32 Id=-1,G=0;FIndex3i Tri;R.I(Id);for(int K=0;K<3;++K)R.I(Tri[K]);if(Flags&8)R.I(G);if(!R.OK||Id<=Last||Id>=int32(MaxT)||!M.IsVertex(Tri.A)||!M.IsVertex(Tri.B)||!M.IsVertex(Tri.C)||Tri.A==Tri.B||Tri.B==Tri.C||Tri.A==Tri.C||G==MAX_int32)return Fail();if(!ChargeTriangle(Tri,VertexReferences,EdgeScanWork))return Fail();Last=Id;if(M.InsertTriangle(Id,Tri,G)!=EMeshResult::Ok)return Fail();}
 if(Flags&16)
 {
  uint32 NU=0,NN=0,NW=0,NP=0,AF=0;R.U(NU);R.U(NN);R.U(NW);R.U(NP);R.U(AF);
  if(!R.OK||NU>8||NN>3||NW>128||NP>128||AF>3||uint64(M.MaxVertexID())*NW*4+uint64(M.MaxTriangleID())*NP*4>MaxBytes)return Fail();
  M.EnableAttributes();auto* A=M.Attributes();A->SetNumUVLayers(NU);A->SetNumNormalLayers(NN);
  for(uint32 L=0;L<NU;++L)if(!ReadOverlay(R,M,A->GetUVLayer(L),2))return Fail();for(uint32 L=0;L<NN;++L)if(!ReadOverlay(R,M,A->GetNormalLayer(L),3))return Fail();if(AF&1){A->EnablePrimaryColors();if(!ReadOverlay(R,M,A->PrimaryColors(),4))return Fail();}
  if(AF&2){if(!R.Room(uint64(NT)*4))return Fail();A->EnableMaterialID();for(int32 T:M.TriangleIndicesItr()){int32 Mat=0;R.I(Mat);if(!R.OK)return Fail();A->GetMaterialID()->SetValue(T,Mat);}}
  if(!R.Room(uint64(NW)*(4+uint64(NV)*4)+uint64(NP)*(4+uint64(NT)*4)))return Fail();A->SetNumWeightLayers(NW);A->SetNumPolygroupLayers(NP);
  TSet<FName> Names;
  for(uint32 L=0;L<NW;++L){FName Name;R.Name(Name);if(!R.OK||Name.IsNone()||Names.Contains(Name))return Fail();Names.Add(Name);auto* Layer=A->GetWeightLayer(L);Layer->SetName(Name);for(int32 Id:M.VertexIndicesItr()){float Value=0;R.F(Value);if(!R.OK)return Fail();Layer->SetValue(Id,&Value);}}
  Names.Reset();
  for(uint32 L=0;L<NP;++L){FName Name;R.Name(Name);if(!R.OK||Name.IsNone()||Names.Contains(Name))return Fail();Names.Add(Name);auto* Layer=A->GetPolygroupLayer(L);Layer->SetName(Name);for(int32 Id:M.TriangleIndicesItr()){int32 Value=0;R.I(Value);if(!R.OK)return Fail();Layer->SetValue(Id,Value);}}
 }
 if(!R.OK||R.Offset!=uint64(Bytes.Num())||!M.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly))return Fail();Out=MoveTemp(M);return true;
}
}
#endif
