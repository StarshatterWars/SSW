#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainNativeFillWorker.h"
#include "MeshTerrainNativeCapAttributes.h"
#include "MeshTerrainWorkerMeshCodec.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Operations/SimpleHoleFiller.h"
#include "EdgeLoop.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include <limits>
namespace
{
UE::Geometry::FDynamicMesh3 NativeCapFixture(bool Colored)
{
 using namespace UE::Geometry;
 FDynamicMesh3 M;M.EnableTriangleGroups();M.EnableVertexNormals(FVector3f(0,0,1));M.EnableVertexColors(FVector3f(.2f,.4f,.6f));M.EnableVertexUVs(FVector2f(.1f,.3f));
 const FVector2d P[]={{0,0},{120,0},{100,100},{0,80}};
 for(int H=0;H<2;++H)for(int I=0;I<4;++I)M.AppendVertex(FVector3d(P[I].X,P[I].Y,H?(I%2?8:-4):-40));
 for(int I=0;I<4;++I){int J=(I+1)%4;M.AppendTriangle(I,J+4,J,4);M.AppendTriangle(I,I+4,J+4,4);}
 M.EnableAttributes();auto* A=M.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnableMaterialID();if(Colored)A->EnablePrimaryColors();A->SetNumWeightLayers(1);A->GetWeightLayer(0)->SetName(TEXT("Grass"));A->SetNumPolygroupLayers(1);A->GetPolygroupLayer(0)->SetName(TEXT("Region"));
 for(int V:M.VertexIndicesItr()){float W=.03f*(V+1);A->GetWeightLayer(0)->SetValue(V,&W);}
 for(int T:M.TriangleIndicesItr())
 {
  A->GetMaterialID()->SetValue(T,0);A->GetPolygroupLayer(0)->SetValue(T,12+T);
  for(int L=0;L<2;++L){FIndex3i E;for(int K=0;K<3;++K)E[K]=A->GetUVLayer(L)->AppendElement(FVector2f(.1f*T+.2f*K,.3f*L));A->GetUVLayer(L)->SetTriangle(T,E);}
  for(int L=0;L<3;++L){FIndex3i E;for(int K=0;K<3;++K)E[K]=A->GetNormalLayer(L)->AppendElement(L==0?FVector3f(0,0,1):L==1?FVector3f(1,0,0):FVector3f(0,1,0));A->GetNormalLayer(L)->SetTriangle(T,E);}
  if(Colored){FIndex3i E;for(int K=0;K<3;++K)E[K]=A->PrimaryColors()->AppendElement(FVector4f(.3f,.2f,.1f,.8f));A->PrimaryColors()->SetTriangle(T,E);}
 }
 return M;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainNativeFillAdaptersTest,"NeoStack.MeshTerrain.NativeFillIsolationAndCapAttributes",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainNativeFillAdaptersTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;using namespace NSAIMeshTerrainHoleFill;
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonDouble=0;Same.EpsilonFloat=0;
 const TArray<int32> LoopVertices={4,5,6,7};FString Error;
 const FTransform Transform(FRotator(17,32,9),FVector(1200,300,800),FVector(2));FHoleFillOptions O;O.Origin=Transform.TransformPosition(FVector::ZeroVector);O.Normal=Transform.TransformVectorNoScale(FVector::UpVector);O.XAxis=Transform.TransformVectorNoScale(FVector::ForwardVector);O.UVLayers={{80,FVector2d(.2,.3)},{140,FVector2d(.4,.5)}};O.Color=FVector4f(.7f,.3f,.1f,.9f);O.MaterialSlot=1;O.TriangleGroup=29;O.PolygroupValues.Add(TEXT("Region"),33);
 for(bool Colored:{false,true})
 {
  const FDynamicMesh3 Original=NativeCapFixture(Colored);FDynamicMesh3 Generated=Original;Generated.SetVertex(0,Generated.GetVertex(0)+FVector3d(0,0,-7));FEdgeLoop Loop(&Generated);if(!TestTrue(TEXT("fixture boundary loop"),Loop.InitializeFromVertices(LoopVertices,true)))return false;FSimpleHoleFiller Fan(&Generated,Loop);Fan.bAutoFillPrimaryColors=false;if(!TestTrue(TEXT("native seed cap fixture"),Fan.Fill(25)))return false;const TArray<int32> Cap=Fan.NewTriangles;const FDynamicMesh3 Before=Generated;
  for(int Case=0;Case<5;++Case)
  {
   auto Bad=O;auto BadCap=Cap;if(Case==0)Bad.UVLayers.Pop();if(Case==1)Bad.PolygroupValues.Reset();if(Case==2)Bad.Color.X=std::numeric_limits<float>::infinity();if(Case==3)BadCap.Add(Cap[0]);if(Case==4)Bad.UVLayers[0]={1e8,FVector2d(1e8,1e8)};
   TestFalse(TEXT("cap malformed schema/duplicate or degenerate UV refuses"),NSAIMeshTerrainNativeCapAttributes::Apply(Generated,Original,Transform,Bad,BadCap,Error));TestTrue(TEXT("cap failure leaves exact input mesh"),Generated.IsSameAs(Before,Same));
  }
  {
   FDynamicMesh3 Overlap=Before;const auto T=Before.GetTriangle(Cap[0]);const auto P0=Before.GetVertex(T.A),P1=Before.GetVertex(T.B),P2=Before.GetVertex(T.C);const auto Center=(P0+P1+P2)/3;
   const int A0=Overlap.AppendVertex((P0+Center)*.5),A1=Overlap.AppendVertex((P1+Center)*.5),A2=Overlap.AppendVertex((P2+Center)*.5);Overlap.AppendTriangle(A0,A1,A2,77);const FDynamicMesh3 OverlapBefore=Overlap;
   TestFalse(TEXT("native cap geometric overlap refuses"),NSAIMeshTerrainNativeCapAttributes::Apply(Overlap,Original,Transform,O,Cap,Error));TestTrue(FString::Printf(TEXT("actual intersection guard reached: %s"),*Error),Error.Contains(TEXT("intersects beyond shared contact")));TestTrue(TEXT("intersection failure atomic"),Overlap.IsSameAs(OverlapBefore,Same));
  }
  if(!TestTrue(FString::Printf(TEXT("native cap attributes apply: %s"),*Error),NSAIMeshTerrainNativeCapAttributes::Apply(Generated,Original,Transform,O,Cap,Error))){AddError(Error);return false;}
  const auto* A=Original.Attributes();const auto* B=Generated.Attributes();TestEqual(TEXT("cap attributes add no vertices"),Generated.VertexCount(),Before.VertexCount());TestEqual(TEXT("cap attributes add no triangles"),Generated.TriangleCount(),Before.TriangleCount());
  for(int V:Before.VertexIndicesItr()){TestTrue(TEXT("native positions and legacy data retained"),Generated.GetVertex(V)==Before.GetVertex(V)&&Generated.GetVertexNormal(V)==Before.GetVertexNormal(V)&&Generated.GetVertexColor(V)==Before.GetVertexColor(V)&&Generated.GetVertexUV(V)==Before.GetVertexUV(V));float Prior=0,After=0;Before.Attributes()->GetWeightLayer(0)->GetValue(V,&Prior);B->GetWeightLayer(0)->GetValue(V,&After);TestEqual(TEXT("native paint interpolation/defaults retained"),After,Prior);}
  for(int T:Original.TriangleIndicesItr())
  {
   TestTrue(TEXT("noncap native topology/material/groups preserved"),Generated.GetTriangle(T)==Original.GetTriangle(T)&&Generated.GetTriangleGroup(T)==Original.GetTriangleGroup(T)&&B->GetMaterialID()->GetValue(T)==A->GetMaterialID()->GetValue(T)&&B->GetPolygroupLayer(0)->GetValue(T)==A->GetPolygroupLayer(0)->GetValue(T));
   for(int K=0;K<3;++K){for(int L=0;L<2;++L){int E=A->GetUVLayer(L)->GetTriangle(T)[K];TestEqual(TEXT("noncap UV IDs"),B->GetUVLayer(L)->GetTriangle(T)[K],E);TestTrue(TEXT("noncap UV values"),B->GetUVLayer(L)->GetElement(E)==A->GetUVLayer(L)->GetElement(E));}for(int L=0;L<3;++L){int E=A->GetNormalLayer(L)->GetTriangle(T)[K];TestEqual(TEXT("noncap normal/tangent IDs"),B->GetNormalLayer(L)->GetTriangle(T)[K],E);TestTrue(TEXT("noncap normal/tangent values"),B->GetNormalLayer(L)->GetElement(E)==A->GetNormalLayer(L)->GetElement(E));}const auto Value=B->PrimaryColors()->GetElement(B->PrimaryColors()->GetTriangle(T)[K]);const auto RGB=Original.GetVertexColor(Original.GetTriangle(T)[K]);TestTrue(TEXT("existing or initialized noncap color preserved"),Value== (Colored?A->PrimaryColors()->GetElement(A->PrimaryColors()->GetTriangle(T)[K]):FVector4f(RGB.X,RGB.Y,RGB.Z,1)));}
  }
  for(int T:Cap)
  {
   const auto V=Generated.GetTriangle(T);const auto N=Generated.GetTriNormal(T);TestEqual(TEXT("cap requested material"),B->GetMaterialID()->GetValue(T),1);TestEqual(TEXT("cap requested base group"),Generated.GetTriangleGroup(T),29);TestEqual(TEXT("cap requested named group"),B->GetPolygroupLayer(0)->GetValue(T),33);FVector2d UV[3];
   for(int K=0;K<3;++K){const auto W=Transform.TransformPosition(Generated.GetVertex(V[K]))-O.Origin;UV[K]=FVector2d(W.Dot(O.XAxis),W.Dot(O.Normal.Cross(O.XAxis)));for(int L=0;L<2;++L)TestTrue(TEXT("cap actual world scale UVs"),B->GetUVLayer(L)->GetElement(B->GetUVLayer(L)->GetTriangle(T)[K]).Equals(FVector2f(UV[K]/O.UVLayers[L].ScaleCm+O.UVLayers[L].Offset),1e-5f));TestTrue(TEXT("cap requested overlay color"),B->PrimaryColors()->GetElement(B->PrimaryColors()->GetTriangle(T)[K])==O.Color);}
   const auto D1=UV[1]-UV[0],D2=UV[2]-UV[0];const double Det=D1.X*D2.Y-D1.Y*D2.X;const auto E1=Generated.GetVertex(V.B)-Generated.GetVertex(V.A),E2=Generated.GetVertex(V.C)-Generated.GetVertex(V.A);const auto DU=(E1*D2.Y-E2*D1.Y)/Det,DV=(E2*D1.X-E1*D2.X)/Det;const auto Tangent=(DU-N*DU.Dot(N)).GetSafeNormal(),Bi=N.Cross(Tangent)*(N.Cross(Tangent).Dot(DV)>=0?1:-1);
   for(int K=0;K<3;++K){TestTrue(TEXT("cap geometric normals"),B->PrimaryNormals()->GetElement(B->PrimaryNormals()->GetTriangle(T)[K]).Equals(FVector3f(N),1e-5f));TestTrue(TEXT("cap UV derivative tangents"),B->PrimaryTangents()->GetElement(B->PrimaryTangents()->GetTriangle(T)[K]).Equals(FVector3f(Tangent),1e-5f));TestTrue(TEXT("cap UV handed bitangents"),B->PrimaryBiTangents()->GetElement(B->PrimaryBiTangents()->GetTriangle(T)[K]).Equals(FVector3f(Bi),1e-5f));}
  }
  TestTrue(TEXT("authored cap strict native validity"),Generated.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
 }
 const FDynamicMesh3 Input=NativeCapFixture(true);FDynamicMesh3 Output=Input;TArray<int32> Cap={123};
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackMeshWorker")))
 {
  for(bool Smooth:{false,true}){NSAIMeshTerrainNativeFillWorker::FOptions Options;Options.Smooth=Smooth;TestFalse(TEXT("unchecked native fillers refused in editor process"),NSAIMeshTerrainNativeFillWorker::Execute(Input,LoopVertices,Options,Output,Cap,Error));TestTrue(TEXT("worker isolation error explicit"),Error.Contains(TEXT("disposable")));TestTrue(TEXT("worker refusal mesh atomic"),Output.IsSameAs(Input,Same));TestTrue(TEXT("worker refusal cap provenance atomic"),Cap==TArray<int32>{123});}
 }
 else
 {
  // These actual native algorithms are exercised only in the disposable worker.
  for(bool Smooth:{false,true})
  {
   NSAIMeshTerrainNativeFillWorker::FOptions Options;Options.Smooth=Smooth;Options.FillDensityScalar=1.25;
   auto Bad=Options;Bad.FillDensityScalar=0;TestFalse(TEXT("worker invalid native options refuse"),NSAIMeshTerrainNativeFillWorker::Execute(Input,LoopVertices,Bad,Output,Cap,Error));
   if(!TestTrue(FString::Printf(TEXT("real native worker fill: %s"),*Error),NSAIMeshTerrainNativeFillWorker::Execute(Input,LoopVertices,Options,Output,Cap,Error)))return false;
   TestTrue(TEXT("real native result has cap faces"),Cap.Num()>0);for(int T:Cap)TestTrue(TEXT("real native provenance valid"),Output.IsTriangle(T));TArray<uint8> Encoded;TestTrue(TEXT("real native result wire validates"),NSAIMeshTerrainWorkerMesh::Encode(Output,Encoded,Error));
   TestTrue(TEXT("real native result cap authoring"),NSAIMeshTerrainNativeCapAttributes::Apply(Output,Input,Transform,O,Cap,Error));
  }
 }
 return true;
}
#endif
