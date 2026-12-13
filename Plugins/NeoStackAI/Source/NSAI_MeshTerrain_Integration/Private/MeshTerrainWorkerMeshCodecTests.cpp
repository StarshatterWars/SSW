#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainWorkerMeshCodec.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshTriangleAttribute.h"
#include "Misc/AutomationTest.h"
#include <limits>

namespace {
UE::Geometry::FDynamicMesh3 WorkerCodecFixture()
{
 using namespace UE::Geometry;
 FDynamicMesh3 M;M.EnableTriangleGroups();M.EnableVertexNormals(FVector3f(0,0,1));M.EnableVertexColors(FVector3f(.2f,.3f,.4f));M.EnableVertexUVs(FVector2f(.1f,.2f));
 const int IDs[]={0,3,5,7};const FVector3d Positions[]={{0,0,0},{100,0,10},{100,100,20},{0,100,-5}};
 for(int I=0;I<4;++I){M.InsertVertex(IDs[I],FVertexInfo(Positions[I]));M.SetVertexNormal(IDs[I],FVector3f(.1f*I,.2f,1));M.SetVertexColor(IDs[I],FVector3f(.1f*I,.3f,.5f));M.SetVertexUV(IDs[I],FVector2f(.2f*I,.4f));}
 M.InsertTriangle(2,FIndex3i(0,5,3),19);M.InsertTriangle(9,FIndex3i(0,7,5),23);
 M.EnableAttributes();auto* A=M.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(2);A->SetNumPolygroupLayers(2);
 for(int L=0;L<2;++L){A->GetWeightLayer(L)->SetName(L?TEXT("Wetness"):TEXT("Grass"));A->GetPolygroupLayer(L)->SetName(L?TEXT("Zone"):TEXT("Region"));for(int V:M.VertexIndicesItr()){float W=.03f*(V+1)*(L+1);A->GetWeightLayer(L)->SetValue(V,&W);}}
 int Base=0;
 for(int T:M.TriangleIndicesItr())
 {
  const FIndex3i Tri=M.GetTriangle(T);FIndex3i E(Base,Base+2,Base+4);
  for(int L=0;L<2;++L){auto* O=A->GetUVLayer(L);for(int K=0;K<3;++K){float V[]={.13f*(T+K),.27f*(L+K)};O->InsertElement(E[K],V);O->SetParentVertex(E[K],Tri[K]);}O->SetTriangle(T,E);}
  for(int L=0;L<3;++L){auto* O=A->GetNormalLayer(L);for(int K=0;K<3;++K){float V[]={float(L==1),float(L==2),float(L==0)};O->InsertElement(E[K],V);O->SetParentVertex(E[K],Tri[K]);}O->SetTriangle(T,E);}
  auto* C=A->PrimaryColors();for(int K=0;K<3;++K){float V[]={.1f*T,.2f*K,.3f,.8f};C->InsertElement(E[K],V);C->SetParentVertex(E[K],Tri[K]);}C->SetTriangle(T,E);
  A->GetMaterialID()->SetValue(T,T==2?0:1);for(int L=0;L<2;++L)A->GetPolygroupLayer(L)->SetValue(T,10*T+L);Base+=6;
 }
 return M;
}
UE::Geometry::FDynamicMesh3::FSameAsOptions ExactCodecOptions()
{
 using namespace UE::Geometry;
 FDynamicMesh3::FSameAsOptions O;O.bIgnoreDataLayout=true;O.bCheckEdgeIDs=false;O.bCheckNormals=true;O.bCheckColors=true;O.bCheckUVs=true;O.bCheckGroups=true;O.bCheckAttributes=true;O.EpsilonFloat=0;O.EpsilonDouble=0;return O;
}
// Native IsSameAs with bIgnoreDataLayout still compares raw overlay storage
// (gaps and ElementTriangles length) for noncompact meshes, which this wire
// format deliberately does not preserve. Compare every live value explicitly.
bool SameCodecMesh(const UE::Geometry::FDynamicMesh3& A,const UE::Geometry::FDynamicMesh3& B)
{
 if(A.VertexCount()!=B.VertexCount()||A.TriangleCount()!=B.TriangleCount()||A.HasVertexNormals()!=B.HasVertexNormals()||A.HasVertexColors()!=B.HasVertexColors()||A.HasVertexUVs()!=B.HasVertexUVs()||A.HasTriangleGroups()!=B.HasTriangleGroups()||A.HasAttributes()!=B.HasAttributes())return false;
 for(int V:A.VertexIndicesItr())
 {
  if(!B.IsVertex(V)||A.GetVertex(V)!=B.GetVertex(V))return false;
  if(A.HasVertexNormals()&&A.GetVertexNormal(V)!=B.GetVertexNormal(V))return false;
  if(A.HasVertexColors()&&A.GetVertexColor(V)!=B.GetVertexColor(V))return false;
  if(A.HasVertexUVs()&&A.GetVertexUV(V)!=B.GetVertexUV(V))return false;
 }
 for(int T:A.TriangleIndicesItr()){if(!B.IsTriangle(T)||A.GetTriangle(T)!=B.GetTriangle(T))return false;if(A.HasTriangleGroups()&&A.GetTriangleGroup(T)!=B.GetTriangleGroup(T))return false;}
 if(!A.HasAttributes())return true;const auto* X=A.Attributes();const auto* Y=B.Attributes();
 if(X->NumUVLayers()!=Y->NumUVLayers()||X->NumNormalLayers()!=Y->NumNormalLayers()||X->NumWeightLayers()!=Y->NumWeightLayers()||X->NumPolygroupLayers()!=Y->NumPolygroupLayers()||X->HasPrimaryColors()!=Y->HasPrimaryColors()||X->HasMaterialID()!=Y->HasMaterialID())return false;
 auto Overlay=[&](const auto* L,const auto* R){if(L->ElementCount()!=R->ElementCount())return false;for(int E:L->ElementIndicesItr())if(!R->IsElement(E)||L->GetParentVertex(E)!=R->GetParentVertex(E)||L->GetElement(E)!=R->GetElement(E))return false;for(int T:A.TriangleIndicesItr()){if(L->IsSetTriangle(T)!=R->IsSetTriangle(T))return false;if(L->IsSetTriangle(T)&&L->GetTriangle(T)!=R->GetTriangle(T))return false;}return true;};
 for(int L=0;L<X->NumUVLayers();++L)if(!Overlay(X->GetUVLayer(L),Y->GetUVLayer(L)))return false;
 for(int L=0;L<X->NumNormalLayers();++L)if(!Overlay(X->GetNormalLayer(L),Y->GetNormalLayer(L)))return false;
 if(X->HasPrimaryColors()&&!Overlay(X->PrimaryColors(),Y->PrimaryColors()))return false;
 if(X->HasMaterialID())for(int T:A.TriangleIndicesItr())if(X->GetMaterialID()->GetValue(T)!=Y->GetMaterialID()->GetValue(T))return false;
 for(int L=0;L<X->NumWeightLayers();++L){if(X->GetWeightLayer(L)->GetName()!=Y->GetWeightLayer(L)->GetName())return false;for(int V:A.VertexIndicesItr()){float P=0,Q=0;X->GetWeightLayer(L)->GetValue(V,&P);Y->GetWeightLayer(L)->GetValue(V,&Q);if(P!=Q)return false;}}
 for(int L=0;L<X->NumPolygroupLayers();++L){if(X->GetPolygroupLayer(L)->GetName()!=Y->GetPolygroupLayer(L)->GetName())return false;for(int T:A.TriangleIndicesItr())if(X->GetPolygroupLayer(L)->GetValue(T)!=Y->GetPolygroupLayer(L)->GetValue(T))return false;}
 return true;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainWorkerCodecTest,"NeoStack.MeshTerrain.WorkerMeshCodecBoundedRoundTrip",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainWorkerCodecTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;using namespace NSAIMeshTerrainWorkerMesh;
 const auto Same=ExactCodecOptions();FDynamicMesh3 Source=WorkerCodecFixture();FString Error;TArray<uint8> Bytes;
 if(!TestTrue(TEXT("rich source fixture valid"),Source.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly)))return false;
 if(!TestTrue(TEXT("encode rich sparse source"),Encode(Source,Bytes,Error))){AddError(Error);return false;}
 TestTrue(TEXT("wire is bounded and nonempty"),Bytes.Num()>0&&Bytes.Num()<1024*1024);
 FDynamicMesh3 Out;
 if(!TestTrue(TEXT("decode rich sparse source"),Decode(Bytes,Out,Error))){AddError(Error);return false;}
 if(!TestTrue(TEXT("exact live geometry, legacy values and supported attributes"),SameCodecMesh(Source,Out)))return false;
 // Dense meshes must also satisfy the native comparison, layout included.
 FDynamicMesh3 Compact=Source;Compact.CompactInPlace();TArray<uint8> CompactBytes;FDynamicMesh3 CompactOut;
 if(!TestTrue(TEXT("compact fixture native roundtrip"),Encode(Compact,CompactBytes,Error)&&Decode(CompactBytes,CompactOut,Error)&&Compact.IsSameAs(CompactOut,Same)&&SameCodecMesh(Compact,CompactOut)))return false;
 if(!TestTrue(TEXT("decoded attribute schema present before inspection"),Out.HasAttributes()&&Out.Attributes()->NumWeightLayers()==2&&Out.Attributes()->NumPolygroupLayers()==2&&Out.Attributes()->NumUVLayers()==2))return false;
 TestTrue(TEXT("sparse vertex and triangle IDs retained"),Out.IsVertex(7)&&!Out.IsVertex(1)&&Out.IsTriangle(9)&&!Out.IsTriangle(0));
 for(int L=0;L<2;++L){TestEqual(TEXT("weight channel name"),Out.Attributes()->GetWeightLayer(L)->GetName(),Source.Attributes()->GetWeightLayer(L)->GetName());TestEqual(TEXT("polygroup name"),Out.Attributes()->GetPolygroupLayer(L)->GetName(),Source.Attributes()->GetPolygroupLayer(L)->GetName());for(int E:Source.Attributes()->GetUVLayer(L)->ElementIndicesItr()){TestTrue(TEXT("sparse overlay ID retained"),Out.Attributes()->GetUVLayer(L)->IsElement(E));TestEqual(TEXT("overlay parent retained"),Out.Attributes()->GetUVLayer(L)->GetParentVertex(E),Source.Attributes()->GetUVLayer(L)->GetParentVertex(E));}}
 const FDynamicMesh3 Sentinel=Out;
 auto Refuse=[&](const TArray<uint8>& Bad,const TCHAR* Label){Error.Reset();const bool Ok=Decode(Bad,Out,Error);return TestFalse(Label,Ok)&&TestFalse(TEXT("refusal has diagnostic"),Error.IsEmpty())&&TestTrue(TEXT("refused decode leaves output exact"),SameCodecMesh(Out,Sentinel));};
 // Every truncated prefix, including fields inside overlays and named layers.
 for(int N=0;N<Bytes.Num();++N){TArray<uint8> Truncated;Truncated.Append(Bytes.GetData(),N);if(!Refuse(Truncated,TEXT("truncated wire refuses before unsafe access")))return false;}
 TArray<uint8> Trailing=Bytes;Trailing.Add(0);if(!Refuse(Trailing,TEXT("trailing wire bytes refuse")))return false;
 TArray<uint8> BadMagic=Bytes;BadMagic[0]^=255;if(!Refuse(BadMagic,TEXT("unknown wire magic/version refuses")))return false;
 // Fixed version1 envelope/fixture offsets exercise validation before insertion.
 auto Field=[&](int Offset,uint32 Value,const TCHAR* Label){TArray<uint8> Bad=Bytes;for(int B=0;B<4;++B)Bad[Offset+B]=uint8(Value>>(8*B));return Refuse(Bad,Label);};
 if(!Field(4,2,TEXT("unknown version refuses"))||!Field(12,65537,TEXT("oversized vertex count refuses"))||!Field(16,131073,TEXT("oversized triangle count refuses"))||!Field(20,65536,TEXT("oversized sparse vertex ID refuses"))||!Field(80,0,TEXT("duplicate vertex ID refuses"))||!Field(28,0x7ff80000,TEXT("decoded NaN coordinate refuses"))||!Field(264,42,TEXT("missing triangle vertex refuses"))||!Field(320,393217,TEXT("oversized overlay count refuses"))||!Field(328,3,TEXT("overlay corner parent mismatch refuses")))return false;
 FDynamicMesh3 Plain;Plain.AppendVertex(FVector3d(0,0,0));Plain.AppendVertex(FVector3d(1,0,0));Plain.AppendVertex(FVector3d(0,1,0));Plain.AppendTriangle(0,2,1);TArray<uint8> PlainBytes;FDynamicMesh3 PlainOut;
 if(!TestTrue(TEXT("minimal attribute-free roundtrip"),Encode(Plain,PlainBytes,Error)&&Decode(PlainBytes,PlainOut,Error)&&Plain.IsSameAs(PlainOut,Same)&&SameCodecMesh(Plain,PlainOut)))return false;
 FDynamicMesh3 Shared=Source;auto* SA=Shared.Attributes();for(int L=0;L<2;++L)SA->GetUVLayer(L)->SetTriangle(9,FIndex3i(0,8,2));for(int L=0;L<3;++L)SA->GetNormalLayer(L)->SetTriangle(9,FIndex3i(0,8,2));SA->PrimaryColors()->SetTriangle(9,FIndex3i(0,8,2));
 TArray<uint8> SharedBytes;FDynamicMesh3 SharedOut;if(!TestTrue(TEXT("shared overlay elements roundtrip"),Encode(Shared,SharedBytes,Error)&&Decode(SharedBytes,SharedOut,Error)&&SameCodecMesh(Shared,SharedOut)))return false;
 FDynamicMesh3 Unset=Source;auto* UA=Unset.Attributes();
 for(int L=0;L<UA->NumUVLayers();++L)UA->GetUVLayer(L)->UnsetTriangle(9);
 for(int L=0;L<UA->NumNormalLayers();++L)UA->GetNormalLayer(L)->UnsetTriangle(9);
 UA->PrimaryColors()->UnsetTriangle(9);
 TArray<uint8> UnsetBytes;FDynamicMesh3 UnsetOut;
 if(!TestTrue(TEXT("unset overlay triangle assignments roundtrip"),Encode(Unset,UnsetBytes,Error)&&Decode(UnsetBytes,UnsetOut,Error)&&SameCodecMesh(Unset,UnsetOut)))return false;
 // Bounded mutations may form valid alternative geometry; accepted results must
 // still be strictly valid. Failures must be atomic regardless of byte position.
 for(int I=0;I<Bytes.Num();I+=FMath::Max(1,Bytes.Num()/64))
 {
  TArray<uint8> Bad=Bytes;Bad[I]^=255;Out=Sentinel;
  if(Decode(Bad,Out,Error))TestTrue(TEXT("accepted perturbed wire strictly valid"),Out.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
  else if(!TestTrue(TEXT("perturbed wire rejection preserves output"),SameCodecMesh(Out,Sentinel)))return false;
 }
 // Native SetVertex silently ignores nonfinite positions; inject NaN through
 // unguarded weight and overlay storage instead so the wire checks are exercised.
 TArray<uint8> OriginalBytes=Bytes;FDynamicMesh3 Nonfinite=Source;const float NaNWeight=std::numeric_limits<float>::quiet_NaN();Nonfinite.Attributes()->GetWeightLayer(0)->SetValue(3,&NaNWeight);
 TestFalse(TEXT("nonfinite encode refuses"),Encode(Nonfinite,Bytes,Error));TestTrue(TEXT("failed encode preserves output bytes"),Bytes==OriginalBytes);
 FDynamicMesh3 NonfiniteUV=Source;NonfiniteUV.Attributes()->GetUVLayer(1)->SetElement(2,FVector2f(std::numeric_limits<float>::infinity(),0));
 TestFalse(TEXT("nonfinite overlay encode refuses"),Encode(NonfiniteUV,Bytes,Error));TestTrue(TEXT("overlay refusal preserves bytes"),Bytes==OriginalBytes);
 FDynamicMesh3 Nameless=Source;Nameless.Attributes()->GetWeightLayer(0)->SetName(NAME_None);
 TestFalse(TEXT("unnamed paint channel refuses"),Encode(Nameless,Bytes,Error));TestTrue(TEXT("schema refusal preserves bytes"),Bytes==OriginalBytes);
 FDynamicMesh3 Labelled=Source;
 PRAGMA_DISABLE_DEPRECATION_WARNINGS
 auto* Labels=new FDynamicMeshTriangleLabelAttribute(&Labelled);Labels->SetValue(2,FName(TEXT("OwnedLabel")));Labelled.Attributes()->AttachTriangleLabelAttribute(FName(TEXT("Labels")),Labels);
 PRAGMA_ENABLE_DEPRECATION_WARNINGS
 TestFalse(TEXT("unsupported triangle labels refuse instead of dropping data"),Encode(Labelled,Bytes,Error));TestTrue(TEXT("label refusal preserves bytes"),Bytes==OriginalBytes);
 // A small wire can still trigger quadratic native edge searches at a high
 // valence vertex. Exercise the independent work budget below size/ID limits.
 FDynamicMesh3 Star;Star.AppendVertex(FVector3d::ZeroVector);constexpr int Ring=5000;
 for(int I=0;I<Ring;++I){const double Angle=2.0*PI*I/Ring;Star.AppendVertex(FVector3d(100*FMath::Cos(Angle),100*FMath::Sin(Angle),0));}
 for(int I=0;I<Ring;++I)Star.AppendTriangle(0,I+1,(I+1)%Ring+1);
 TestFalse(TEXT("high valence mesh refuses within geometry count budget"),Encode(Star,Bytes,Error));
 TestTrue(TEXT("work budget refusal preserves wire output"),Bytes==OriginalBytes);
 TestFalse(TEXT("work budget refusal has a diagnostic"),Error.IsEmpty());
 return true;
}
#endif
