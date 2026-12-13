#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainHoleFillBinding.h"
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/Material.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
namespace {
UE::Geometry::FDynamicMesh3 HoleFixture(const TArray<FVector2d>& Polygon)
{
 using namespace UE::Geometry;
 FDynamicMesh3 M;M.EnableTriangleGroups();M.EnableVertexNormals(FVector3f(0,0,1));M.EnableVertexColors(FVector3f(.2f,.3f,.4f));M.EnableVertexUVs(FVector2f(.2f,.7f));M.EnableAttributes();auto* A=M.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(1);A->GetWeightLayer(0)->SetName(TEXT("Grass"));A->SetNumPolygroupLayers(1);A->GetPolygroupLayer(0)->SetName(TEXT("Region"));
 for(int H=0;H<2;++H)for(const auto& P:Polygon){int V=M.AppendVertex(FVector3d(P.X,P.Y,H?0:-20));float W=.01f*(V+1);A->GetWeightLayer(0)->SetValue(V,&W);}
 const int N=Polygon.Num();for(int I=0;I<N;++I){int J=(I+1)%N;M.AppendTriangle(I,J+N,J,10+I);M.AppendTriangle(I,I+N,J+N,20+I);}
 for(int T:M.TriangleIndicesItr()){auto Tri=M.GetTriangle(T);for(int L=0;L<2;++L){FIndex3i U;for(int K=0;K<3;++K)U[K]=A->GetUVLayer(L)->AppendElement(FVector2f(T*.1f+K*.2f,L+.3f));A->GetUVLayer(L)->SetTriangle(T,U);}for(int L=0;L<3;++L){FIndex3i O;for(int K=0;K<3;++K)O[K]=A->GetNormalLayer(L)->AppendElement(L==0?FVector3f(0,0,1):L==1?FVector3f(1,0,0):FVector3f(0,1,0));A->GetNormalLayer(L)->SetTriangle(T,O);}FIndex3i C;for(int K=0;K<3;++K)C[K]=A->PrimaryColors()->AppendElement(FVector4f(.2f,.4f,.6f,.8f));A->PrimaryColors()->SetTriangle(T,C);A->GetMaterialID()->SetValue(T,0);A->GetPolygroupLayer(0)->SetValue(T,80+T);}
 return M;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainHoleFillTest,"NeoStack.MeshTerrain.SourceHoleFillAttributesUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainHoleFillTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;using namespace NSAIMeshTerrainHoleFill;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Dedicated fixture flag required"));return true;}
 auto* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);auto* LP=W->PersistentLevel->GetPackage();const bool LD=LP->IsDirty();auto* P=CreatePackage(*FString::Printf(TEXT("/Temp/HoleFill_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(P,TEXT("Definition"),RF_Transactional));auto* M0=NewObject<UMaterial>(P,TEXT("Material0"));auto* M1=NewObject<UMaterial>(P,TEXT("Material1"));
 ON_SCOPE_EXIT{NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);TArray<AActor*> A,T;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())T.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())A.Add(*It);}A.Append(T);for(auto* Actor:A){auto* AP=Actor->GetPackage();if(TestTrue(TEXT("owned hole fixture cleanup"),W->EditorDestroyActor(Actor,true))&&AP!=LP)AP->SetDirtyFlag(false);}LP->SetDirtyFlag(LD);P->SetDirtyFlag(false);};
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;FString Error;
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 for(const TArray<FVector2d>& Polygon:TArray<TArray<FVector2d>>{{{0,0},{100,0},{100,40},{40,40},{40,100},{0,100}},{{0,0},{100,0},{0,100}}})
 {
  const int N=Polygon.Num();const FTransform Transform(FRotator(20,35,10),FVector(2000,1000,300),FVector(2));TArray<FSourceSection> Sections;auto& S=Sections.AddDefaulted_GetRef();S.Mesh=HoleFixture(Polygon);S.WorldTransform=Transform;S.Materials={M0,M1};TArray<FString> IDs;AMeshPartition* Out=nullptr;if(!TestTrue(TEXT("create rich hole fixture"),CommitSources(Terrain,Terrain?nullptr:Definition.Get(),MoveTemp(Sections),TEXT("Hole fixture"),Session,Out,IDs,Error))){AddError(Error);return false;}Terrain=Out;auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!Source)return false;const FDynamicMesh3 Original=*Source->GetMesh();const auto Guid=Source->GetOwner()->GetActorGuid();
  FHoleFillOptions O;O.BoundaryEdgeId=Original.FindEdge(N,N+1);O.Origin=Transform.TransformPosition(FVector::ZeroVector);O.Normal=Transform.TransformVectorNoScale(FVector::UpVector);O.XAxis=Transform.TransformVectorNoScale(FVector::ForwardVector);O.MaterialSlot=1;O.TriangleGroup=42;O.PolygroupValues.Add(TEXT("Region"),7);O.Color=FVector4f(.1f,.3f,.5f,.7f);O.UVLayers={{100,FVector2d(.2,.3)},{50,FVector2d(.4,.6)}};
  auto Clean=[&](){Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);};auto Unchanged=[&](){return TestTrue(TEXT("refusal restores exact source"),Source->GetMesh()->IsSameAs(Original,Same))&&TestFalse(TEXT("source clean"),Source->GetOwner()->GetPackage()->IsDirty())&&TestFalse(TEXT("terrain clean"),Terrain->GetPackage()->IsDirty())&&TestFalse(TEXT("level clean"),LP->IsDirty());};
  FHoleFillResult R;
  if(N==6)for(int Scenario=0;Scenario<3;++Scenario)
  {
   FDynamicMesh3 BadMesh=Original;
   if(Scenario==0)BadMesh.SetVertex(N+2,BadMesh.GetVertex(N+2)+FVector3d(0,0,2));
   else if(Scenario==1){const auto APos=BadMesh.GetVertex(N+1),BPos=BadMesh.GetVertex(N+4);BadMesh.SetVertex(N+1,BPos);BadMesh.SetVertex(N+4,APos);}
   else
   {
    const int V0=BadMesh.AppendVertex(FVector3d(10,10,0)),V1=BadMesh.AppendVertex(FVector3d(20,10,0)),V2=BadMesh.AppendVertex(FVector3d(10,20,0));const int T=BadMesh.AppendTriangle(V0,V1,V2);auto* Attr=BadMesh.Attributes();
    for(int L=0;L<2;++L){FIndex3i U;for(int K=0;K<3;++K)U[K]=Attr->GetUVLayer(L)->AppendElement(FVector2f(K*.1f,.2f));Attr->GetUVLayer(L)->SetTriangle(T,U);}
    for(int L=0;L<3;++L){FIndex3i E;for(int K=0;K<3;++K)E[K]=Attr->GetNormalLayer(L)->AppendElement(L==0?FVector3f(0,0,1):L==1?FVector3f(1,0,0):FVector3f(0,1,0));Attr->GetNormalLayer(L)->SetTriangle(T,E);}
    FIndex3i C;for(int K=0;K<3;++K)C[K]=Attr->PrimaryColors()->AppendElement(FVector4f(1,1,1,1));Attr->PrimaryColors()->SetTriangle(T,C);
   }
   TArray<FSourceSection> BadSections;auto& BS=BadSections.AddDefaulted_GetRef();BS.Mesh=BadMesh;BS.WorldTransform=Transform;BS.Materials={M0,M1};TArray<FString> BadIDs;AMeshPartition* BadTerrain=nullptr;
   if(!CommitSources(Terrain,nullptr,MoveTemp(BadSections),TEXT("Invalid geometric hole fixture"),Session,BadTerrain,BadIDs,Error)){AddError(Error);return false;}
   auto* BadSource=FindObject<UMeshProviderModifier>(nullptr,*BadIDs[0]);if(!BadSource)return false;const FDynamicMesh3 BadBefore=*BadSource->GetMesh();BadSource->GetOwner()->GetPackage()->SetDirtyFlag(false);Clean();
   TestFalse(Scenario==0?TEXT("nonplanar loop refuses"):Scenario==1?TEXT("crossing loop refuses"):TEXT("coplanar overlapping face refuses"),FillHoleSource(BadSource,O,Session,R,Error));TestTrue(TEXT("geometric refusal leaves full source unchanged"),BadSource->GetMesh()->IsSameAs(BadBefore,Same));TestFalse(TEXT("geometric refusal source clean"),BadSource->GetOwner()->GetPackage()->IsDirty());if(!Unchanged())return false;
  }
  for(int Invalid=0;Invalid<5;++Invalid){auto Bad=O;if(Invalid==0)Bad.BoundaryEdgeId=-1;if(Invalid==1)Bad.Normal=FVector::ZeroVector;if(Invalid==2)Bad.Origin+=Bad.Normal*10;if(Invalid==3)Bad.UVLayers.Pop();if(Invalid==4)Bad.MaterialSlot=2;Clean();TestFalse(TEXT("invalid cap contract refuses"),FillHoleSource(Source,Bad,Session,R,Error));if(!Unchanged())return false;}
  Clean();NSAIMeshTerrainTopology::SetSourceEditFailureForTest(true);const bool Success=FillHoleSource(Source,O,Session,R,Error);NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);TestFalse(TEXT("postwrite fill compensates"),Success);if(!TestTrue(FString::Printf(TEXT("postwrite injection reached: %s"),*Error),Error.Contains(TEXT("Injected")))||!Unchanged())return false;
  if(!TestTrue(FString::Printf(TEXT("fill planar loop: %s"),*Error),FillHoleSource(Source,O,Session,R,Error))){AddError(Error);return false;}
  const FDynamicMesh3 Filled=*Source->GetMesh();TestTrue(TEXT("fill changed"),R.Changed);TestEqual(TEXT("loop size"),R.BoundaryVertices,N);TestEqual(TEXT("earclip n-minus-two faces"),R.AddedTriangleIds.Num(),N-2);TestEqual(TEXT("no generated vertices"),Filled.VertexCount(),Original.VertexCount());TestTrue(TEXT("filled topology strictly valid"),Filled.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
  auto Conflict=O;FHoleFillResult ConflictResult;Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);TestFalse(TEXT("already capped conflicting boundary refuses"),FillHoleSource(Source,Conflict,Session,ConflictResult,Error));TestTrue(TEXT("conflict preserves exact filled source"),Source->GetMesh()->IsSameAs(Filled,Same));TestFalse(TEXT("conflict keeps source clean"),Source->GetOwner()->GetPackage()->IsDirty());
  const auto* A=Original.Attributes();const auto* B=Filled.Attributes();for(int V:Original.VertexIndicesItr()){TestTrue(TEXT("existing positions exact"),Filled.GetVertex(V)==Original.GetVertex(V));TestTrue(TEXT("legacy normal/color/UV exact"),Filled.GetVertexNormal(V)==Original.GetVertexNormal(V)&&Filled.GetVertexColor(V)==Original.GetVertexColor(V)&&Filled.GetVertexUV(V)==Original.GetVertexUV(V));float X=0,Y=0;A->GetWeightLayer(0)->GetValue(V,&X);B->GetWeightLayer(0)->GetValue(V,&Y);TestEqual(TEXT("existing named paint weights exact"),Y,X);}
  for(int L=0;L<2;++L)for(int E:A->GetUVLayer(L)->ElementIndicesItr())TestTrue(TEXT("existing UV elements unchanged"),B->GetUVLayer(L)->GetElement(E)==A->GetUVLayer(L)->GetElement(E));
  for(int L=0;L<3;++L)for(int E:A->GetNormalLayer(L)->ElementIndicesItr())TestTrue(TEXT("existing normal/tangent elements unchanged"),B->GetNormalLayer(L)->GetElement(E)==A->GetNormalLayer(L)->GetElement(E));
  for(int E:A->PrimaryColors()->ElementIndicesItr())TestTrue(TEXT("existing color elements unchanged"),B->PrimaryColors()->GetElement(E)==A->PrimaryColors()->GetElement(E));
  for(int T:Original.TriangleIndicesItr()){TestTrue(TEXT("existing triangle winding exact"),Filled.GetTriangle(T)==Original.GetTriangle(T));TestEqual(TEXT("existing group exact"),Filled.GetTriangleGroup(T),Original.GetTriangleGroup(T));TestEqual(TEXT("existing material exact"),B->GetMaterialID()->GetValue(T),A->GetMaterialID()->GetValue(T));TestEqual(TEXT("existing polygroup exact"),B->GetPolygroupLayer(0)->GetValue(T),A->GetPolygroupLayer(0)->GetValue(T));for(int L=0;L<2;++L)TestTrue(TEXT("existing UV overlay indices exact"),B->GetUVLayer(L)->GetTriangle(T)==A->GetUVLayer(L)->GetTriangle(T));for(int L=0;L<3;++L)TestTrue(TEXT("existing frame indices exact"),B->GetNormalLayer(L)->GetTriangle(T)==A->GetNormalLayer(L)->GetTriangle(T));}
  double Area=0;for(int T:R.AddedTriangleIds){Area+=Filled.GetTriArea(T);TestEqual(TEXT("cap material"),B->GetMaterialID()->GetValue(T),1);TestEqual(TEXT("cap group"),Filled.GetTriangleGroup(T),42);TestEqual(TEXT("cap named group"),B->GetPolygroupLayer(0)->GetValue(T),7);TestTrue(TEXT("cap geometric normal upward"),Filled.GetTriNormal(T).Z>.999);const auto Tri=Filled.GetTriangle(T);for(int K=0;K<3;++K){const auto Local=Filled.GetVertex(Tri[K]);for(int L=0;L<2;++L){const auto UV=B->GetUVLayer(L)->GetElement(B->GetUVLayer(L)->GetTriangle(T)[K]);const FVector2f Expected(Local.X*2/O.UVLayers[L].ScaleCm+O.UVLayers[L].Offset.X,Local.Y*2/O.UVLayers[L].ScaleCm+O.UVLayers[L].Offset.Y);TestTrue(TEXT("cap world-centimeter UV projection"),UV.Equals(Expected,1e-5f));}TestTrue(TEXT("cap frame normal"),B->PrimaryNormals()->GetElement(B->PrimaryNormals()->GetTriangle(T)[K]).Equals(FVector3f(0,0,1),1e-5f));TestTrue(TEXT("cap frame tangent"),B->PrimaryTangents()->GetElement(B->PrimaryTangents()->GetTriangle(T)[K]).Equals(FVector3f(1,0,0),1e-5f));TestTrue(TEXT("cap frame bitangent"),B->PrimaryBiTangents()->GetElement(B->PrimaryBiTangents()->GetTriangle(T)[K]).Equals(FVector3f(0,1,0),1e-5f));TestTrue(TEXT("cap color"),B->PrimaryColors()->GetElement(B->PrimaryColors()->GetTriangle(T)[K]).Equals(O.Color,0));}}
  TestTrue(TEXT("cap area exact concave/triangle"),FMath::IsNearlyEqual(Area,N==6?6400.0:5000.0,1e-6));TestTrue(TEXT("source identity and transform retained"),FindObject<UMeshProviderModifier>(nullptr,*IDs[0])==Source&&Source->GetOwner()->GetActorGuid()==Guid&&Source->GetComponentTransform().Equals(Transform,1e-8));
  if(!TestTrue(TEXT("Undo cap"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo restores all rich data"),Source->GetMesh()->IsSameAs(Original,Same));if(!TestTrue(TEXT("Redo cap"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo exact cap"),Source->GetMesh()->IsSameAs(Filled,Same));
  if(N==3)
  {
   FDynamicMesh3 Uncolored=Original;Uncolored.Attributes()->DisablePrimaryColors();
   TArray<FSourceSection> NewSections;auto& NS=NewSections.AddDefaulted_GetRef();NS.Mesh=Uncolored;NS.WorldTransform=Transform;NS.Materials={M0,M1};TArray<FString> NewIDs;AMeshPartition* Existing=nullptr;
   if(!CommitSources(Terrain,nullptr,MoveTemp(NewSections),TEXT("Legacy color cap fixture"),Session,Existing,NewIDs,Error))return false;
   auto* Plain=FindObject<UMeshProviderModifier>(nullptr,*NewIDs[0]);if(!Plain)return false;const FDynamicMesh3 PlainBefore=*Plain->GetMesh();
   FHoleFillResult PlainResult;if(!TestTrue(FString::Printf(TEXT("cap creates missing color overlay: %s"),*Error),FillHoleSource(Plain,O,Session,PlainResult,Error))){AddError(Error);return false;}
   const auto* Colors=Plain->GetMesh()->Attributes()->PrimaryColors();if(!TestNotNull(TEXT("new color overlay exists"),Colors))return false;
   for(int T:PlainBefore.TriangleIndicesItr()){const auto Tri=PlainBefore.GetTriangle(T),Elements=Colors->GetTriangle(T);for(int K=0;K<3;++K){const auto Legacy=PlainBefore.GetVertexColor(Tri[K]);TestTrue(TEXT("legacy RGB preserved in generated prior-face overlay"),Colors->GetElement(Elements[K]).Equals(FVector4f(Legacy.X,Legacy.Y,Legacy.Z,1),0));}}
   for(int T:PlainResult.AddedTriangleIds)for(int K=0;K<3;++K)TestTrue(TEXT("new cap color independent of legacy color"),Colors->GetElement(Colors->GetTriangle(T)[K]).Equals(O.Color,0));
   if(!TestTrue(TEXT("Undo removes generated color layout"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo exact absent color layout and geometry"),Plain->GetMesh()->IsSameAs(PlainBefore,Same));
  }
 }
 // Nonplanar saddle and concave loops preserve authored 3D positions while
 // triangulating their simple explicit-frame projection.
 for(const TArray<FVector2d>& Polygon:TArray<TArray<FVector2d>>{{{0,0},{100,0},{100,100},{0,100}},{{0,0},{100,0},{100,40},{40,40},{40,100},{0,100}}})
 {
  const int Count=Polygon.Num();FDynamicMesh3 Input=HoleFixture(Polygon);
  for(int I=0;I<Count;++I){auto V=Input.GetVertex(Count+I);V.Z=(I%2?12.0:-8.0);Input.SetVertex(Count+I,V);}
  const FTransform Transform(FRotator(15,30,5),FVector(3000,2000,500),FVector(2));TArray<FSourceSection> Staged;auto& Item=Staged.AddDefaulted_GetRef();Item.Mesh=Input;Item.WorldTransform=Transform;Item.Materials={M0,M1};TArray<FString> IDs;AMeshPartition* Existing=nullptr;
  if(!CommitSources(Terrain,nullptr,MoveTemp(Staged),TEXT("Nonplanar hole fixture"),Session,Existing,IDs,Error)){AddError(Error);return false;}auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!Source)return false;
  const FDynamicMesh3 Initial=*Source->GetMesh();FHoleFillOptions O;O.BoundaryEdgeId=Initial.FindEdge(Count,Count+1);O.Origin=Transform.TransformPosition(FVector::ZeroVector);const FVector LocalN=FVector(.15,.1,1).GetSafeNormal();const FVector LocalX=(FVector::ForwardVector-LocalN*LocalN.X).GetSafeNormal();O.Normal=Transform.TransformVectorNoScale(LocalN);O.XAxis=Transform.TransformVectorNoScale(LocalX);O.UVLayers={{75,FVector2d(.1,.2)},{150,FVector2d(.3,.4)}};O.MaterialSlot=1;O.TriangleGroup=55;O.PolygroupValues.Add(TEXT("Region"),9);O.Color=FVector4f(.3f,.2f,.1f,.8f);
  auto Clean=[&](){Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);};auto Unchanged=[&](){return TestTrue(TEXT("3D refusal exact mesh"),Source->GetMesh()->IsSameAs(Initial,Same))&&TestFalse(TEXT("3D refusal source clean"),Source->GetOwner()->GetPackage()->IsDirty())&&TestFalse(TEXT("3D refusal terrain clean"),Terrain->GetPackage()->IsDirty())&&TestFalse(TEXT("3D refusal level clean"),LP->IsDirty());};
  FHoleFillResult R;Clean();TestFalse(TEXT("default planar refuses nonplanar boundary"),FillHoleSource(Source,O,Session,R,Error));if(!Unchanged())return false;
  O.Method=EHoleFillMethod::EarClip3D;
  auto Bad=O;Bad.PlaneToleranceSpecified=true;TestFalse(TEXT("3D rejects explicit planar tolerance"),FillHoleSource(Source,Bad,Session,R,Error));if(!Unchanged())return false;
  Bad=O;Bad.Normal=Transform.TransformVectorNoScale(FVector::ForwardVector);Bad.XAxis=Transform.TransformVectorNoScale(FVector::RightVector);TestFalse(TEXT("folded edge-on projection refuses"),FillHoleSource(Source,Bad,Session,R,Error));if(!Unchanged())return false;
  NSAIMeshTerrainTopology::SetSourceEditFailureForTest(true);const bool Injected=FillHoleSource(Source,O,Session,R,Error);NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);TestFalse(TEXT("3D postwrite injection compensates"),Injected);if(!TestTrue(FString::Printf(TEXT("3D injection stage reached: %s"),*Error),Error.Contains(TEXT("Injected")))||!Unchanged())return false;
  if(!TestTrue(FString::Printf(TEXT("nonplanar fill succeeds: %s"),*Error),FillHoleSource(Source,O,Session,R,Error))){AddError(Error);return false;}
  const FDynamicMesh3 Filled=*Source->GetMesh();const auto* A=Initial.Attributes();const auto* B=Filled.Attributes();TestEqual(TEXT("3D no added vertices"),Filled.VertexCount(),Initial.VertexCount());TestEqual(TEXT("3D n-minus-two triangles"),R.AddedTriangleIds.Num(),Count-2);TestTrue(TEXT("reported deviation is nonzero"),R.MaximumPlaneDeviation>1);
  for(int V:Initial.VertexIndicesItr()){TestTrue(TEXT("3D preserves every authored vertex/legacy attribute"),Filled.GetVertex(V)==Initial.GetVertex(V)&&Filled.GetVertexNormal(V)==Initial.GetVertexNormal(V)&&Filled.GetVertexColor(V)==Initial.GetVertexColor(V)&&Filled.GetVertexUV(V)==Initial.GetVertexUV(V));float AV=0,BV=0;A->GetWeightLayer(0)->GetValue(V,&AV);B->GetWeightLayer(0)->GetValue(V,&BV);TestEqual(TEXT("3D named weights preserved"),BV,AV);}
  for(int T:Initial.TriangleIndicesItr()){TestTrue(TEXT("3D existing topology preserved"),Filled.GetTriangle(T)==Initial.GetTriangle(T));TestTrue(TEXT("3D old group/material/named group preserved"),Filled.GetTriangleGroup(T)==Initial.GetTriangleGroup(T)&&B->GetMaterialID()->GetValue(T)==A->GetMaterialID()->GetValue(T)&&B->GetPolygroupLayer(0)->GetValue(T)==A->GetPolygroupLayer(0)->GetValue(T));}
  for(int L=0;L<2;++L)for(int E:A->GetUVLayer(L)->ElementIndicesItr())TestTrue(TEXT("3D old UV elements exact"),B->GetUVLayer(L)->GetElement(E)==A->GetUVLayer(L)->GetElement(E));for(int L=0;L<3;++L)for(int E:A->GetNormalLayer(L)->ElementIndicesItr())TestTrue(TEXT("3D old frame elements exact"),B->GetNormalLayer(L)->GetElement(E)==A->GetNormalLayer(L)->GetElement(E));for(int E:A->PrimaryColors()->ElementIndicesItr())TestTrue(TEXT("3D old colors exact"),B->PrimaryColors()->GetElement(E)==A->PrimaryColors()->GetElement(E));
  for(int T:R.AddedTriangleIds)
  {
   const auto Tri=Filled.GetTriangle(T);const FVector3d P0=Filled.GetVertex(Tri.A),P1=Filled.GetVertex(Tri.B),P2=Filled.GetVertex(Tri.C),N=Filled.GetTriNormal(T);FVector2d UV[3];
   for(int K=0;K<3;++K){const FVector World=Transform.TransformPosition(Filled.GetVertex(Tri[K]))-O.Origin;UV[K]=FVector2d(World.Dot(O.XAxis),World.Dot(O.Normal.Cross(O.XAxis)));for(int L=0;L<2;++L){const FVector2d Expected=UV[K]/O.UVLayers[L].ScaleCm+O.UVLayers[L].Offset;TestTrue(TEXT("3D UV matches tilted world frame"),B->GetUVLayer(L)->GetElement(B->GetUVLayer(L)->GetTriangle(T)[K]).Equals(FVector2f(Expected),1e-5f));}}
   const FVector2d D1=UV[1]-UV[0],D2=UV[2]-UV[0];const double Det=D1.X*D2.Y-D1.Y*D2.X;const FVector3d DU=((P1-P0)*D2.Y-(P2-P0)*D1.Y)/Det,DV=((P2-P0)*D1.X-(P1-P0)*D2.X)/Det;const FVector3d Tangent=(DU-N*DU.Dot(N)).GetSafeNormal();const FVector3d Bitangent=N.Cross(Tangent)*(N.Cross(Tangent).Dot(DV)>=0?1:-1);
   for(int K=0;K<3;++K){TestTrue(TEXT("3D cap normals agree with actual native geometry"),B->PrimaryNormals()->GetElement(B->PrimaryNormals()->GetTriangle(T)[K]).Equals(FVector3f(N),1e-5f));TestTrue(TEXT("3D tangent follows UV derivative"),B->PrimaryTangents()->GetElement(B->PrimaryTangents()->GetTriangle(T)[K]).Equals(FVector3f(Tangent),1e-5f));TestTrue(TEXT("3D bitangent follows UV handedness"),B->PrimaryBiTangents()->GetElement(B->PrimaryBiTangents()->GetTriangle(T)[K]).Equals(FVector3f(Bitangent),1e-5f));}
  }
  if(!TestTrue(TEXT("Undo nonplanar cap"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo exact nonplanar rich source"),Source->GetMesh()->IsSameAs(Initial,Same));if(!TestTrue(TEXT("Redo nonplanar cap"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo exact nonplanar cap"),Source->GetMesh()->IsSameAs(Filled,Same));
 }
 // Native fans add a true 3D arithmetic centroid (except the native triangle
 // special case). Center paint policy is independent of explicit cap overlays.
 const TArray<TArray<FVector2d>> FanPolygons={{{0,0},{100,0},{0,100}},{{0,0},{120,0},{90,80},{0,40}},{{0,0},{100,0},{65,40},{100,100},{0,100}},{{0,0},{100,0},{100,40},{40,40},{40,100},{0,100}}};
 for(int Fixture=0;Fixture<FanPolygons.Num();++Fixture)for(int Policy=0;Policy<(Fixture==3?1:2);++Policy)
 {
  const auto& Polygon=FanPolygons[Fixture];const int Count=Polygon.Num();FDynamicMesh3 Input=HoleFixture(Polygon);Input.Attributes()->SetNumWeightLayers(2);Input.Attributes()->GetWeightLayer(1)->SetName(TEXT("Wetness"));
  FVector3d MeanPosition=FVector3d::Zero(),MeanNormal=FVector3d::Zero(),MeanColor=FVector3d::Zero();FVector2d MeanUV=FVector2d::Zero();double MeanWeights[2]={0,0};
  for(int V:Input.VertexIndicesItr())
  {
   const FVector3f Normal=Fixture==1?FVector3f(0,0,V%2?1:-1):FVector3f(FVector3d(.1*(V+1),.2,1).GetSafeNormal());Input.SetVertexNormal(V,Normal);Input.SetVertexColor(V,FVector3f(.02f*(V+1),.03f*(V+1),.04f*(V+1)));Input.SetVertexUV(V,FVector2f(.17f*V,.31f*V));float Wet=.07f*(V+1);Input.Attributes()->GetWeightLayer(1)->SetValue(V,&Wet);
   if(V>=Count){if(Fixture==1){auto FanPosition=Input.GetVertex(V);FanPosition.Z=((V-Count)%2?12.0:-8.0);Input.SetVertex(V,FanPosition);}MeanPosition+=Input.GetVertex(V);MeanNormal+=FVector3d(Normal);MeanColor+=FVector3d(Input.GetVertexColor(V));MeanUV+=FVector2d(Input.GetVertexUV(V));for(int L=0;L<2;++L){float Weight=0;Input.Attributes()->GetWeightLayer(L)->GetValue(V,&Weight);MeanWeights[L]+=Weight;}}
  }
  MeanPosition/=Count;MeanColor/=Count;MeanUV/=Count;MeanNormal=MeanNormal.GetSafeNormal();for(double& Weight:MeanWeights)Weight/=Count;
  const FTransform Transform(FRotator(15,30,5),FVector(4000,3000,600),FVector(2));TArray<FSourceSection> Sections;auto& Item=Sections.AddDefaulted_GetRef();Item.Mesh=Input;Item.WorldTransform=Transform;Item.Materials={M0,M1};TArray<FString> IDs;AMeshPartition* Existing=nullptr;
  if(!CommitSources(Terrain,nullptr,MoveTemp(Sections),TEXT("Fan hole fixture"),Session,Existing,IDs,Error)){AddError(Error);return false;}auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!Source)return false;const FDynamicMesh3 Initial=*Source->GetMesh();
  FHoleFillOptions O;O.Method=EHoleFillMethod::Fan;if(Policy){O.CenterAttributesSpecified=true;O.CenterAttributes=ECenterAttributes::NativeDefaults;}O.BoundaryEdgeId=Initial.FindEdge(Count,Count+1);O.Origin=Transform.TransformPosition(FVector::ZeroVector);const FVector LocalN=FVector(.1,.05,1).GetSafeNormal(),LocalX=(FVector::ForwardVector-LocalN*LocalN.X).GetSafeNormal();O.Normal=Transform.TransformVectorNoScale(LocalN);O.XAxis=Transform.TransformVectorNoScale(LocalX);O.UVLayers={{75,FVector2d(.1,.2)},{125,FVector2d(.3,.4)}};O.MaterialSlot=1;O.TriangleGroup=61;O.PolygroupValues.Add(TEXT("Region"),17);O.Color=FVector4f(.4f,.3f,.2f,.9f);
  auto Clean=[&](){Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LP->SetDirtyFlag(false);};auto Unchanged=[&](){return TestTrue(TEXT("fan refusal preserves exact source"),Source->GetMesh()->IsSameAs(Initial,Same))&&TestFalse(TEXT("fan refusal source clean"),Source->GetOwner()->GetPackage()->IsDirty())&&TestFalse(TEXT("fan refusal terrain clean"),Terrain->GetPackage()->IsDirty())&&TestFalse(TEXT("fan refusal level clean"),LP->IsDirty());};
  FHoleFillResult R;Clean();
  if(Fixture==3){TestFalse(TEXT("fan arithmetic centroid outside concave kernel refuses"),FillHoleSource(Source,O,Session,R,Error));TestTrue(FString::Printf(TEXT("fan kernel guard reached: %s"),*Error),Error.Contains(TEXT("strict projected polygon kernel")));if(!Unchanged())return false;continue;}
  if(Fixture==0&&Policy==0)
  {
   FDynamicMesh3 Blocked=Initial;const int V0=Blocked.AppendVertex(FVector3d(10,10,0)),V1=Blocked.AppendVertex(FVector3d(20,10,0)),V2=Blocked.AppendVertex(FVector3d(10,20,0));const int T=Blocked.AppendTriangle(V0,V2,V1,70);auto* Attr=Blocked.Attributes();
   for(int L=0;L<2;++L){FIndex3i E;for(int K=0;K<3;++K)E[K]=Attr->GetUVLayer(L)->AppendElement(FVector2f(K*.1f,.2f));Attr->GetUVLayer(L)->SetTriangle(T,E);}for(int L=0;L<3;++L){FIndex3i E;for(int K=0;K<3;++K)E[K]=Attr->GetNormalLayer(L)->AppendElement(L==0?FVector3f(0,0,1):L==1?FVector3f(1,0,0):FVector3f(0,1,0));Attr->GetNormalLayer(L)->SetTriangle(T,E);}FIndex3i Colors;for(int K=0;K<3;++K)Colors[K]=Attr->PrimaryColors()->AppendElement(FVector4f(1,1,1,1));Attr->PrimaryColors()->SetTriangle(T,Colors);
   TArray<FSourceSection> BadSections;auto& S=BadSections.AddDefaulted_GetRef();S.Mesh=Blocked;S.WorldTransform=Transform;S.Materials={M0,M1};TArray<FString> BadIDs;
   if(!CommitSources(Terrain,nullptr,MoveTemp(BadSections),TEXT("Fan intersection fixture"),Session,Existing,BadIDs,Error))return false;auto* Bad=FindObject<UMeshProviderModifier>(nullptr,*BadIDs[0]);if(!Bad)return false;const FDynamicMesh3 BadBefore=*Bad->GetMesh();Clean();Bad->GetOwner()->GetPackage()->SetDirtyFlag(false);
   TestFalse(TEXT("fan overlap refuses after valid projection"),FillHoleSource(Bad,O,Session,R,Error));TestTrue(FString::Printf(TEXT("fan intersection guard actually reached: %s"),*Error),Error.Contains(TEXT("intersects existing geometry")));TestTrue(TEXT("fan overlap full source preserved"),Bad->GetMesh()->IsSameAs(BadBefore,Same));TestFalse(TEXT("fan overlap source clean"),Bad->GetOwner()->GetPackage()->IsDirty());if(!Unchanged())return false;
  }

  NSAIMeshTerrainTopology::SetSourceEditFailureForTest(true);const bool Injected=FillHoleSource(Source,O,Session,R,Error);NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);TestFalse(TEXT("fan postwrite failure compensates"),Injected);if(!TestTrue(FString::Printf(TEXT("fan actual postwrite stage: %s"),*Error),Error.Contains(TEXT("Injected")))||!Unchanged())return false;
  if(!TestTrue(FString::Printf(TEXT("fan native fill succeeds: %s"),*Error),FillHoleSource(Source,O,Session,R,Error))){AddError(Error);return false;}
  const FDynamicMesh3 Filled=*Source->GetMesh();const auto* A=Initial.Attributes();const auto* B=Filled.Attributes();const int AddedVertices=Count==3?0:1;
  TestEqual(TEXT("fan native triangle special case vertex count"),R.AddedVertexIds.Num(),AddedVertices);TestEqual(TEXT("fan resulting vertex count"),Filled.VertexCount(),Initial.VertexCount()+AddedVertices);TestEqual(TEXT("fan face count"),R.AddedTriangleIds.Num(),Count==3?1:Count);TestTrue(TEXT("fan topology strictly valid"),Filled.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
  if(AddedVertices)
  {
   const int Center=R.AddedVertexIds[0];TestTrue(TEXT("center is arithmetic mean of boundary 3D vertices"),Filled.GetVertex(Center).Equals(MeanPosition,1e-10));if(Fixture==1)TestTrue(TEXT("asymmetric nonplanar known centroid"),Filled.GetVertex(Center).Equals(FVector3d(52.5,30,2),1e-10));
   FVector3d ExpectedNormal=MeanNormal;if(Fixture==1){ExpectedNormal=FVector3d::Zero();for(int T:R.AddedTriangleIds)ExpectedNormal+=Filled.GetTriNormal(T)*Filled.GetTriArea(T);ExpectedNormal=ExpectedNormal.GetSafeNormal();TestTrue(TEXT("zero boundary-normal average fixture"),MeanNormal.SquaredLength()==0);}
   TestTrue(TEXT("center normalized average or area-weighted geometric fallback"),Filled.GetVertexNormal(Center).Equals(Policy?FVector3f::UnitY():FVector3f(ExpectedNormal),1e-6f));TestTrue(TEXT("center legacy RGB policy"),Filled.GetVertexColor(Center).Equals(Policy?FVector3f::One():FVector3f(MeanColor),1e-6f));TestTrue(TEXT("center legacy UV policy"),Filled.GetVertexUV(Center).Equals(Policy?FVector2f::Zero():FVector2f(MeanUV),1e-6f));
   for(int L=0;L<2;++L){float Weight=0;B->GetWeightLayer(L)->GetValue(Center,&Weight);TestTrue(TEXT("center named paint channel policy"),FMath::IsNearlyEqual(double(Weight),Policy?0.0:MeanWeights[L],1e-6));}
  }
  for(int V:Initial.VertexIndicesItr()){TestTrue(TEXT("fan old vertex geometry and legacy attributes exact"),Filled.GetVertex(V)==Initial.GetVertex(V)&&Filled.GetVertexNormal(V)==Initial.GetVertexNormal(V)&&Filled.GetVertexColor(V)==Initial.GetVertexColor(V)&&Filled.GetVertexUV(V)==Initial.GetVertexUV(V));for(int L=0;L<2;++L){float X=0,Y=0;A->GetWeightLayer(L)->GetValue(V,&X);B->GetWeightLayer(L)->GetValue(V,&Y);TestEqual(TEXT("fan existing named weights exact"),X,Y);}}
  for(int T:Initial.TriangleIndicesItr()){TestTrue(TEXT("fan prior topology/groups/material/named groups exact"),Filled.GetTriangle(T)==Initial.GetTriangle(T)&&Filled.GetTriangleGroup(T)==Initial.GetTriangleGroup(T)&&B->GetMaterialID()->GetValue(T)==A->GetMaterialID()->GetValue(T)&&B->GetPolygroupLayer(0)->GetValue(T)==A->GetPolygroupLayer(0)->GetValue(T));for(int L=0;L<2;++L)TestTrue(TEXT("fan prior UV element indices exact"),B->GetUVLayer(L)->GetTriangle(T)==A->GetUVLayer(L)->GetTriangle(T));for(int L=0;L<3;++L)TestTrue(TEXT("fan prior frame indices exact"),B->GetNormalLayer(L)->GetTriangle(T)==A->GetNormalLayer(L)->GetTriangle(T));TestTrue(TEXT("fan prior color indices exact"),B->PrimaryColors()->GetTriangle(T)==A->PrimaryColors()->GetTriangle(T));}
  for(int L=0;L<2;++L)for(int E:A->GetUVLayer(L)->ElementIndicesItr())TestTrue(TEXT("fan prior UV values exact"),B->GetUVLayer(L)->GetElement(E)==A->GetUVLayer(L)->GetElement(E));for(int L=0;L<3;++L)for(int E:A->GetNormalLayer(L)->ElementIndicesItr())TestTrue(TEXT("fan prior frame values exact"),B->GetNormalLayer(L)->GetElement(E)==A->GetNormalLayer(L)->GetElement(E));for(int E:A->PrimaryColors()->ElementIndicesItr())TestTrue(TEXT("fan prior color values exact"),B->PrimaryColors()->GetElement(E)==A->PrimaryColors()->GetElement(E));
  for(int T:R.AddedTriangleIds)
  {
   const auto Tri=Filled.GetTriangle(T);const FVector3d P0=Filled.GetVertex(Tri.A),P1=Filled.GetVertex(Tri.B),P2=Filled.GetVertex(Tri.C),N=Filled.GetTriNormal(T);FVector2d UV[3];TestTrue(TEXT("fan geometric normal follows native top winding"),N.Z>0);TestEqual(TEXT("fan cap material"),B->GetMaterialID()->GetValue(T),1);TestEqual(TEXT("fan cap group"),Filled.GetTriangleGroup(T),61);TestEqual(TEXT("fan cap named group"),B->GetPolygroupLayer(0)->GetValue(T),17);
   for(int K=0;K<3;++K){const FVector World=Transform.TransformPosition(Filled.GetVertex(Tri[K]))-O.Origin;UV[K]=FVector2d(World.Dot(O.XAxis),World.Dot(O.Normal.Cross(O.XAxis)));for(int L=0;L<2;++L)TestTrue(TEXT("fan cap UV explicit tilted world frame"),B->GetUVLayer(L)->GetElement(B->GetUVLayer(L)->GetTriangle(T)[K]).Equals(FVector2f(UV[K]/O.UVLayers[L].ScaleCm+O.UVLayers[L].Offset),1e-5f));TestTrue(TEXT("fan cap explicit overlay color independent of center legacy RGB"),B->PrimaryColors()->GetElement(B->PrimaryColors()->GetTriangle(T)[K]).Equals(O.Color,0));}
   const FVector2d D1=UV[1]-UV[0],D2=UV[2]-UV[0];const double Det=D1.X*D2.Y-D1.Y*D2.X;const FVector3d DU=((P1-P0)*D2.Y-(P2-P0)*D1.Y)/Det,DV=((P2-P0)*D1.X-(P1-P0)*D2.X)/Det,Tangent=(DU-N*DU.Dot(N)).GetSafeNormal(),Bitangent=N.Cross(Tangent)*(N.Cross(Tangent).Dot(DV)>=0?1:-1);
   for(int K=0;K<3;++K){TestTrue(TEXT("fan cap true geometric overlay normal"),B->PrimaryNormals()->GetElement(B->PrimaryNormals()->GetTriangle(T)[K]).Equals(FVector3f(N),1e-5f));TestTrue(TEXT("fan derivative tangent"),B->PrimaryTangents()->GetElement(B->PrimaryTangents()->GetTriangle(T)[K]).Equals(FVector3f(Tangent),1e-5f));TestTrue(TEXT("fan derivative handed bitangent"),B->PrimaryBiTangents()->GetElement(B->PrimaryBiTangents()->GetTriangle(T)[K]).Equals(FVector3f(Bitangent),1e-5f));}
  }
  if(!TestTrue(TEXT("Undo fan"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo fan exact original including no center"),Source->GetMesh()->IsSameAs(Initial,Same));if(!TestTrue(TEXT("Redo fan"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo fan exact geometry and all attributes"),Source->GetMesh()->IsSameAs(Filled,Same));
 }
 return true;
}
#endif
