#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainWeldBinding.h"
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
namespace
{
UE::Geometry::FDynamicMesh3 MakeWeldFixture()
{
 using namespace UE::Geometry;
 FDynamicMesh3 M;M.EnableTriangleGroups();M.EnableAttributes();auto* A=M.Attributes();A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(1);A->GetWeightLayer(0)->SetName(TEXT("Grass"));
 const FVector3d Positions[]={{0,0,0},{1,0,0},{1,2,0},{0,2,0},{1.1,0,0},{2,0,0},{2,2,0},{1.1,2,0},{1.1,1,0}};
 for(int32 I=0;I<9;++I){const int32 V=M.AppendVertex(Positions[I]);const float Weight=I<4?.2f:.8f;A->GetWeightLayer(0)->SetValue(V,&Weight);}
 const FIndex3i Faces[]={{0,1,2},{0,2,3},{4,5,8},{5,6,8},{6,7,8}};
 for(int32 I=0;I<5;++I)
 {
  const int32 T=M.AppendTriangle(Faces[I],I+10);FIndex3i UV,N,X,Y,C;
  for(int32 K=0;K<3;++K){const auto P=M.GetVertex(Faces[I][K]);UV[K]=A->PrimaryUV()->AppendElement(FVector2f(P.X+I*.01,P.Y));N[K]=A->PrimaryNormals()->AppendElement(FVector3f(0,0,1));X[K]=A->PrimaryTangents()->AppendElement(FVector3f(1,0,0));Y[K]=A->PrimaryBiTangents()->AppendElement(FVector3f(0,1,0));C[K]=A->PrimaryColors()->AppendElement(FVector4f(I*.1f,.2f,.3f,1));}
  A->PrimaryUV()->SetTriangle(T,UV);A->PrimaryNormals()->SetTriangle(T,N);A->PrimaryTangents()->SetTriangle(T,X);A->PrimaryBiTangents()->SetTriangle(T,Y);A->PrimaryColors()->SetTriangle(T,C);A->GetMaterialID()->SetValue(T,0);
 }
 return M;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainWeldTest,"NeoStack.MeshTerrain.SourceWeldSpansUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainWeldTest::RunTest(const FString& Parameters)
{
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;using namespace NSAIMeshTerrainWeld;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: isolated WP fixture flag required"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 UPackage* LevelPackage=W->PersistentLevel->GetPackage();const bool WasDirty=LevelPackage->IsDirty();
 auto* Package=CreatePackage(*FString::Printf(TEXT("/Temp/WeldFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));
 ON_SCOPE_EXIT{NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())Actors.Add(*It);}Actors.Append(Terrains);for(auto* Actor:Actors){auto* P=Actor->GetPackage();W->EditorDestroyActor(Actor,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(WasDirty);Package->SetDirtyFlag(false);};
 TArray<FSourceSection> Sections;auto& Section=Sections.AddDefaulted_GetRef();Section.Mesh=MakeWeldFixture();Section.WorldTransform=FTransform(FRotator(0,90,0),FVector(1000,2000,300),FVector(2));
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;TArray<FString> IDs;FString Error;
 if(!TestTrue(TEXT("create weld source"),CommitSources(nullptr,Definition.Get(),MoveTemp(Sections),TEXT("Weld fixture"),Session,Terrain,IDs,Error))){AddError(Error);return false;}
 auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!TestNotNull(TEXT("weld source"),Source))return false;
 const FDynamicMesh3 Original=*Source->GetMesh();const auto Transform=Source->GetComponentTransform();const auto Guid=Source->GetOwner()->GetActorGuid();
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 auto Clean=[&](){Source->GetOwner()->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(false);};
 auto OriginalClean=[&](){return TestTrue(TEXT("original exact mesh retained"),Source->GetMesh()->IsSameAs(Original,Same))&&TestFalse(TEXT("source remains clean"),Source->GetOwner()->GetPackage()->IsDirty())&&TestFalse(TEXT("terrain remains clean"),Terrain->GetPackage()->IsDirty())&&TestFalse(TEXT("level remains clean"),LevelPackage->IsDirty());};
 FWeldResult Result;Clean();
 TestFalse(TEXT("world distance refuses before write"),WeldSource(Source,{1,2},{7,8,4},.1,0,false,Session,Result,Error));if(!TestTrue(TEXT("distance preflight reached"),Error.Contains(TEXT("max_distance")))||!OriginalClean())return false;
 TestFalse(TEXT("nonboundary pair refuses"),WeldSource(Source,{0,2},{7,8,4},1,0,false,Session,Result,Error));if(!OriginalClean())return false;
 TestFalse(TEXT("closed/repeated span refuses"),WeldSource(Source,{1,2,1},{7,8,4},1,0,false,Session,Result,Error));if(!OriginalClean())return false;
 NSAIMeshTerrainTopology::SetSourceEditFailureForTest(true);const bool Injected=WeldSource(Source,{1,2},{7,8,4},.3,.5,false,Session,Result,Error);NSAIMeshTerrainTopology::SetSourceEditFailureForTest(false);
 TestFalse(TEXT("postwrite weld failure compensates"),Injected);if(!TestTrue(FString::Printf(TEXT("write injection actual: %s"),*Error),Error.Contains(TEXT("Injected")))||!OriginalClean())return false;
 if(!TestTrue(FString::Printf(TEXT("unequal span weld: %s"),*Error),WeldSource(Source,{2,1},{4,8,7},.3,.5,false,Session,Result,Error))){AddError(Error);return false;}
 TestTrue(TEXT("weld changed mesh"),Result.Changed);TestEqual(TEXT("one midpoint equalization split"),Result.EqualizationSplits,1);TestEqual(TEXT("weld final vertex count"),Result.VerticesAfter,7);TestEqual(TEXT("weld final triangle count"),Result.TrianglesAfter,6);TestEqual(TEXT("three discard vertices removed"),Result.RemovedVertexIds.Num(),3);
 const FDynamicMesh3 Welded=*Source->GetMesh();TestTrue(TEXT("weld strictly valid"),Welded.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
 for(int32 V:{1,2}){TestTrue(TEXT("midpoint moves keep position"),FMath::IsNearlyEqual(Welded.GetVertex(V).X,1.05,1e-8));float Value=0;Welded.Attributes()->GetWeightLayer(0)->GetValue(V,&Value);TestTrue(TEXT("weights blend at interpolation"),FMath::IsNearlyEqual(Value,.5f,1e-6f));}
 for(int32 T:{2,3,4}){TestTrue(TEXT("discard-side original triangles survive"),Welded.IsTriangle(T));TestEqual(TEXT("triangle group survives weld"),Welded.GetTriangleGroup(T),Original.GetTriangleGroup(T));for(int32 K=0;K<3;++K){const auto O=Original.Attributes()->PrimaryUV()->GetTriangle(T),N=Welded.Attributes()->PrimaryUV()->GetTriangle(T);TestTrue(TEXT("UV seam corners remain exact"),Welded.Attributes()->PrimaryUV()->GetElement(N[K]).Equals(Original.Attributes()->PrimaryUV()->GetElement(O[K]),0));const auto OC=Original.Attributes()->PrimaryColors()->GetTriangle(T),NC=Welded.Attributes()->PrimaryColors()->GetTriangle(T);TestTrue(TEXT("color corners remain exact"),Welded.Attributes()->PrimaryColors()->GetElement(NC[K]).Equals(Original.Attributes()->PrimaryColors()->GetElement(OC[K]),0));}}
 TestTrue(TEXT("source identity/transform remains"),FindObject<UMeshProviderModifier>(nullptr,*IDs[0])==Source&&Source->GetOwner()->GetActorGuid()==Guid&&Source->GetComponentTransform().Equals(Transform,0));
 if(!TestTrue(TEXT("Undo weld"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo restores all source attributes"),Source->GetMesh()->IsSameAs(Original,Same));
 if(!TestTrue(TEXT("Redo weld"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo restores exact weld"),Source->GetMesh()->IsSameAs(Welded,Same));
 // A boundary band has an attached triangle fan outside the strip. Welding
 // its two opposite boundaries must delete the strip but retain that fan.
 FDynamicMesh3 Band;const FVector3d BP[]={{0,0,0},{2,0,0},{0,1,0},{2,1,0},{-1,.5,0},{-1,-.5,0}};
 for(const auto& P:BP)Band.AppendVertex(P);Band.AppendTriangle(0,1,3);Band.AppendTriangle(0,3,2);Band.AppendTriangle(2,4,0);Band.AppendTriangle(4,5,0);
 TArray<FSourceSection> BandSections;auto& BS=BandSections.AddDefaulted_GetRef();BS.Mesh=Band;BS.WorldTransform=FTransform::Identity;TArray<FString> BandIDs;AMeshPartition* Existing=nullptr;
 if(!TestTrue(TEXT("create deletion-policy fixture"),CommitSources(Terrain,nullptr,MoveTemp(BandSections),TEXT("Weld deletion fixture"),Session,Existing,BandIDs,Error)))return false;
 auto* BandSource=FindObject<UMeshProviderModifier>(nullptr,*BandIDs[0]);if(!TestNotNull(TEXT("band provider"),BandSource))return false;
 const FDynamicMesh3 BandBefore=*BandSource->GetMesh();auto* BandPackage=BandSource->GetOwner()->GetPackage();BandPackage->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(false);
 TestFalse(TEXT("deletion disabled refuses native triangle loss"),WeldSource(BandSource,{0,1},{3,2},1.01,0,false,Session,Result,Error));
 if(!TestTrue(FString::Printf(TEXT("actual deletion-policy refusal: %s"),*Error),Error.Contains(TEXT("triangle deletion"))))return false;
 TestTrue(TEXT("deletion refusal leaves full original mesh"),BandSource->GetMesh()->IsSameAs(BandBefore,Same));TestFalse(TEXT("deletion refusal source stays clean"),BandPackage->IsDirty());TestFalse(TEXT("deletion refusal terrain stays clean"),Terrain->GetPackage()->IsDirty());TestFalse(TEXT("deletion refusal level stays clean"),LevelPackage->IsDirty());
 if(!TestTrue(FString::Printf(TEXT("explicit deletion weld: %s"),*Error),WeldSource(BandSource,{0,1},{3,2},1.01,0,true,Session,Result,Error))){AddError(Error);return false;}
 TestTrue(TEXT("explicit deletion returns removed triangle IDs"),Result.RemovedTriangleIds.Num()>0&&Result.TrianglesAfter<Result.TrianglesBefore);
 for(int32 ID:Result.RemovedTriangleIds)TestTrue(TEXT("reported deleted triangle existed and is absent"),BandBefore.IsTriangle(ID)&&!BandSource->GetMesh()->IsTriangle(ID));
 for(int32 T:BandSource->GetMesh()->TriangleIndicesItr())TestTrue(TEXT("surviving triangles have positive area"),BandSource->GetMesh()->GetTriArea(T)>1e-20);
 const FDynamicMesh3 BandAfter=*BandSource->GetMesh();
 if(!TestTrue(TEXT("Undo deletion weld"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo restores deleted triangles"),BandSource->GetMesh()->IsSameAs(BandBefore,Same));
 if(!TestTrue(TEXT("Redo deletion weld"),GEditor->RedoTransaction()))return false;TestTrue(TEXT("Redo exact explicit deletion result"),BandSource->GetMesh()->IsSameAs(BandAfter,Same));return true;
}
#endif
