#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainMergeBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/Material.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Lua/NeoLuaState.h"
#include "Lua/LuaBindingRegistry.h"
#include "Editor/TransBuffer.h"
#include <sol/sol.hpp>
#include "ObjectTools.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
namespace
{
UE::Geometry::FDynamicMesh3 MakeMergeFixture(int32 Source)
{
 using namespace UE::Geometry;
 FDynamicMesh3 M;M.EnableVertexNormals(FVector3f(0,.6f,.8f));M.EnableVertexColors(FVector3f(.2f,.3f,.4f));M.EnableVertexUVs(FVector2f(.25f,.75f));M.EnableTriangleGroups();M.EnableAttributes();auto* A=M.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(2);A->SetNumPolygroupLayers(2);
 const FName Weights[3][2]={{TEXT("Grass"),TEXT("Mud")},{TEXT("Mud"),TEXT("Grass")},{TEXT("Mud"),TEXT("Snow")}};
 const FName Groups[3][2]={{TEXT("Region"),TEXT("Layer")},{TEXT("Layer"),TEXT("Region")},{TEXT("Layer"),TEXT("Extra")}};
 for(int32 L=0;L<2;++L){A->GetWeightLayer(L)->SetName(Weights[Source][L]);A->GetPolygroupLayer(L)->SetName(Groups[Source][L]);}
 const FVector3d P[]={FVector3d(0,0,0),FVector3d(100,0,0),FVector3d(100,100,20),FVector3d(0,100,20)};
 for(int32 I=0;I<4;++I){const int32 V=M.AppendVertex(P[I]);M.SetVertexColor(V,FVector3f(.1f*(Source+1),.1f*(I+1),.4f));M.SetVertexUV(V,FVector2f(I*.2f,.7f));for(int32 L=0;L<2;++L){const float Value=.1f*(Source+1)+.02f*L+.01f*I;A->GetWeightLayer(L)->SetValue(V,&Value);}}
 for(int32 Face=0;Face<2;++Face)
 {
  const int32 T=Face==0?M.AppendTriangle(0,1,2,10+Source*3):M.AppendTriangle(0,2,3,11+Source*3);
  A->GetMaterialID()->SetValue(T,Source==0?Face+1:(Source==1?Face:Face*2));for(int32 L=0;L<2;++L)A->GetPolygroupLayer(L)->SetValue(T,100*Source+10*L+Face+1);
  FIndex3i UV0,UV1,N,X,Y,C;for(int32 K=0;K<3;++K){UV0[K]=A->GetUVLayer(0)->AppendElement(FVector2f(Source*.1f+Face*.25f,K*.2f));UV1[K]=A->GetUVLayer(1)->AppendElement(FVector2f(K*.1f,.5f+Face*.1f));N[K]=A->PrimaryNormals()->AppendElement(FVector3f(0,0,1));X[K]=A->PrimaryTangents()->AppendElement(FVector3f(1,0,0));Y[K]=A->PrimaryBiTangents()->AppendElement(FVector3f(0,1,0));C[K]=A->PrimaryColors()->AppendElement(FVector4f(.1f*(Source+1),.2f*(K+1),.3f*(Face+1),.8f));}
  A->GetUVLayer(0)->SetTriangle(T,UV0);A->GetUVLayer(1)->SetTriangle(T,UV1);A->PrimaryNormals()->SetTriangle(T,N);A->PrimaryTangents()->SetTriangle(T,X);A->PrimaryBiTangents()->SetTriangle(T,Y);A->PrimaryColors()->SetTriangle(T,C);
 }
 return M;
}
struct FMergeSnapshot
{
 UE::MeshPartition::UMeshProviderModifier* Source=nullptr;AActor* Actor=nullptr;FString Path,ActorPath,PackagePath;FGuid Guid;FTransform Transform;UE::Geometry::FDynamicMesh3 Mesh;TArray<UMaterialInterface*> Materials;
};
UE::Geometry::FDynamicMesh3::FSameAsOptions ExactMeshOptions()
{
 using namespace UE::Geometry;
 FDynamicMesh3::FSameAsOptions S;S.bCheckEdgeIDs=true;S.bCheckNormals=true;S.bCheckColors=true;S.bCheckUVs=true;S.bCheckGroups=true;S.bCheckAttributes=true;S.EpsilonFloat=0;S.EpsilonDouble=0;return S;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainMergeTest,"NeoStack.MeshTerrain.SourceMergeAttributesUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainMergeTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;
 using namespace NSAIMeshTerrainImport;using namespace NSAIMeshTerrainMerge;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: dedicated WP fixture flag required"));return true;}
 auto* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);auto* LevelPackage=W->PersistentLevel->GetPackage();const bool LevelDirty=LevelPackage->IsDirty();
 auto* Package=CreatePackage(*FString::Printf(TEXT("/Temp/MergeFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));
 const FString RunnerAssetPath=TEXT("/Game/NeoStackSupport/MeshTerrain/M_MergeRunner_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
 const FString RunnerAssetObjectPath=RunnerAssetPath+TEXT(".")+FPackageName::GetLongPackageAssetName(RunnerAssetPath);
 ON_SCOPE_EXIT{if(auto* Asset=FindObject<UMaterial>(nullptr,*RunnerAssetObjectPath)){auto* P=Asset->GetPackage();TestTrue(TEXT("cleanup owned unsaved runner asset"),ObjectTools::DeleteSingleObject(Asset,false));P->SetDirtyFlag(false);}SetMergeFailureForTest(0);SetMergeRecoveryFailureForTest(false);TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())Actors.Add(*It);}Actors.Append(Terrains);for(auto* A:Actors){auto* P=A->GetPackage();if(TestTrue(TEXT("owned merge fixture cleanup"),W->EditorDestroyActor(A,true))&&P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(LevelDirty);Package->SetDirtyFlag(false);};
 auto* M0=NewObject<UMaterial>(Package,TEXT("M0"));auto* M1=NewObject<UMaterial>(Package,TEXT("M1"));auto* M2=NewObject<UMaterial>(Package,TEXT("M2"));
 const TArray<TArray<UMaterialInterface*>> MaterialSets={{M0,M0,M1},{M1,M2},{nullptr,M0,M2}};
 const FTransform Transforms[]={FTransform(FRotator(0,30,0),FVector(2000,1000,300),FVector(2)),FTransform(FRotator(0,-45,0),FVector(2300,1000,350),FVector(.5)),FTransform(FRotator(0,90,0),FVector(2000,1400,400),FVector(1.25))};
 TArray<FSourceSection> Sections;for(int32 I=0;I<3;++I){auto& S=Sections.AddDefaulted_GetRef();S.Mesh=MakeMergeFixture(I);S.WorldTransform=Transforms[I];S.Materials=MaterialSets[I];}
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;TArray<FString> IDs;FString Error;
 if(!TestTrue(TEXT("three rich sources created"),CommitSources(nullptr,Definition.Get(),MoveTemp(Sections),TEXT("Merge fixture"),Session,Terrain,IDs,Error))){AddError(Error);return false;}
 TArray<FMergeSnapshot> Snapshots;TArray<UMeshProviderModifier*> Sources;TMap<UPackage*,bool> Dirty;
 for(int32 I=0;I<IDs.Num();++I){auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[I]);if(!TestNotNull(TEXT("source fixture provider"),Source))return false;Sources.Add(Source);auto& S=Snapshots.AddDefaulted_GetRef();S.Source=Source;S.Actor=Source->GetOwner();S.Path=Source->GetPathName();S.ActorPath=S.Actor->GetPathName();S.PackagePath=S.Actor->GetPackage()->GetName();S.Guid=S.Actor->GetActorGuid();S.Transform=Source->GetComponentTransform();S.Mesh=*Source->GetMesh();S.Materials=MaterialSets[I];}
 if(!TestEqual(TEXT("fixture count"),Sources.Num(),3))return false;
 auto Clean=[&](){Dirty.Reset();Dirty.Add(LevelPackage,false);Dirty.Add(Terrain->GetPackage(),false);for(const auto& S:Snapshots)Dirty.Add(S.Actor->GetPackage(),false);for(auto& P:Dirty)P.Key->SetDirtyFlag(false);};
 auto CheckClean=[&](){bool Good=true;for(const auto& P:Dirty)Good&=TestEqual(*FString::Printf(TEXT("dirty restored for %s"),*P.Key->GetName()),P.Key->IsDirty(),P.Value);return Good;};
 auto Count=[&](){int32 N=0;for(TActorIterator<AActor> It(W);It;++It)if(auto* C=It->FindComponentByClass<UMeshProviderModifier>())if(C->GetAffectedMeshPartition()==Terrain)++N;return N;};
 auto CheckOriginal=[&](){bool Good=TestEqual(TEXT("all three identities restored"),Count(),3);for(const auto& S:Snapshots){auto* C=FindObject<UMeshProviderModifier>(nullptr,*S.Path);if(!TestTrue(TEXT("exact original provider identity"),IsValid(C)&&C==S.Source))return false;Good&=TestTrue(TEXT("exact original actor/path/GUID/package"),C->GetOwner()==S.Actor&&S.Actor->GetPathName()==S.ActorPath&&S.Actor->GetActorGuid()==S.Guid&&S.Actor->GetPackage()->GetName()==S.PackagePath);Good&=TestTrue(TEXT("original mesh and every attribute restored"),C->GetMesh()->IsSameAs(S.Mesh,ExactMeshOptions()));Good&=TestTrue(TEXT("original registration/parent/transform restored"),C->IsRegistered()&&S.Actor->GetAttachParentActor()==Terrain&&C->GetComponentTransform().Equals(S.Transform,1e-6));auto* D=Cast<UDynamicMeshComponent>(C->GetDefaultSubobjectByName(TEXT("MeshComponent")));if(!TestNotNull(TEXT("material component restored"),D))return false;Good&=TestEqual(TEXT("original material slot count"),D->GetNumMaterials(),S.Materials.Num());for(int32 I=0;I<S.Materials.Num();++I)Good&=TestTrue(TEXT("original material slot object"),D->GetMaterial(I)==S.Materials[I]);}return Good;};
 FMergeResult Merge;TArray<UMeshProviderModifier*> Others={Sources[1],Sources[2]};
 for(const TArray<UMeshProviderModifier*>& Invalid:TArray<TArray<UMeshProviderModifier*>>{{},{Sources[0]},{Sources[1],Sources[1]},{nullptr}}){Clean();TestFalse(TEXT("invalid merge selection refuses"),MergeSources(Sources[0],Invalid,Session,Merge,Error));if(!CheckOriginal()||!CheckClean())return false;}
 const FString OriginalLabel=Snapshots[0].Actor->GetActorLabel();
 // Destructive merge cannot silently drop an extra authored component on a
 // consumed actor. Keep an independent earlier edit in history during refusal.
 auto* ExtraLight=NewObject<UPointLightComponent>(Snapshots[1].Actor,NAME_None,RF_Transactional);
 Snapshots[1].Actor->AddInstanceComponent(ExtraLight);ExtraLight->SetMobility(EComponentMobility::Movable);ExtraLight->SetupAttachment(Snapshots[1].Actor->GetRootComponent());ExtraLight->RegisterComponent();
 if(!TestTrue(TEXT("extra light attached to consumed provider root"),ExtraLight->GetAttachParent()==Snapshots[1].Actor->GetRootComponent()))return false;
 ON_SCOPE_EXIT{if(IsValid(ExtraLight))ExtraLight->DestroyComponent();};
 {FScopedTransaction Earlier(FText::FromString(TEXT("Extra component refusal earlier edit")));Snapshots[0].Actor->Modify();Snapshots[0].Actor->SetActorLabel(TEXT("Earlier component refusal edit"));}
 Clean();TestFalse(TEXT("extra authored component on consumed actor refuses merge"),MergeSources(Sources[0],Others,Session,Merge,Error));
 if(!TestTrue(FString::Printf(TEXT("extra component refusal diagnostic: %s"),*Error),Error.Contains(TEXT("component"),ESearchCase::IgnoreCase)))return false;
 if(!CheckOriginal()||!CheckClean())return false;TestTrue(TEXT("refusal preserves extra component identity and registration"),IsValid(ExtraLight)&&ExtraLight->IsRegistered()&&ExtraLight->GetOwner()==Snapshots[1].Actor);TestEqual(TEXT("component refusal preserves earlier edit"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Earlier component refusal edit")));
 if(!TestTrue(TEXT("component refusal preserves earlier Undo"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("earlier label restored after component refusal"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
 ExtraLight->DestroyComponent();if(!CheckOriginal())return false;

 {FScopedTransaction Outer(FText::FromString(TEXT("Merge nested refusal test")));Snapshots[0].Actor->Modify();Snapshots[0].Actor->SetActorLabel(TEXT("Earlier nested edit"));TestFalse(TEXT("nested merge refuses before mutation"),MergeSources(Sources[0],Others,Session,Merge,Error));if(!CheckOriginal())return false;TestEqual(TEXT("nested earlier label preserved"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Earlier nested edit")));}
 if(!TestTrue(TEXT("nested earlier transaction stays undoable"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("nested Undo restores prior label"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
 for(int32 Stage:{1,2,3})
 {
  {FScopedTransaction Earlier(FText::FromString(TEXT("Merge earlier history test")));Snapshots[0].Actor->Modify();Snapshots[0].Actor->SetActorLabel(TEXT("Earlier completed edit"));}
  Clean();SetMergeFailureForTest(Stage);const bool Success=MergeSources(Sources[0],Others,Session,Merge,Error);SetMergeFailureForTest(0);
  if(!TestFalse(TEXT("injected destructive merge refuses"),Success))return false;
  const FString ExpectedInjection=Stage==1?TEXT("Injected merge failure after retained write"):FString::Printf(TEXT("Injected merge failure after deletion %d"),Stage-1);
  if(!TestTrue(FString::Printf(TEXT("merge injection%d reached actual error: %s"),Stage,*Error),Error.Contains(ExpectedInjection)))return false;
  if(!CheckOriginal()||!CheckClean())return false;TestEqual(TEXT("recovery preserves earlier completed edit"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Earlier completed edit")));
  if(!TestTrue(TEXT("earlier history survives failed-operation recovery"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("earlier Undo is still next"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);if(!CheckOriginal())return false;
 }
 Clean();SetMergeFailureForTest(2);SetMergeRecoveryFailureForTest(true);const bool Incomplete=MergeSources(Sources[0],Others,Session,Merge,Error);SetMergeFailureForTest(0);SetMergeRecoveryFailureForTest(false);
 TestFalse(TEXT("failed recovery is not success"),Incomplete);if(!TestTrue(FString::Printf(TEXT("failed recovery actual error: %s"),*Error),Error.Contains(TEXT("Injected merge failure after deletion 1"))&&Error.Contains(TEXT("recovery incomplete"))))return false;TestEqual(TEXT("one successful deletion remains when recovery is skipped"),Count(),2);TestTrue(TEXT("incomplete recovery retains changed mesh"),Sources[0]->GetMesh()->TriangleCount()==6);
 if(!TestTrue(TEXT("failed recovery retains native Undo"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 if(!TestTrue(TEXT("destructive merge succeeds"),MergeSources(Sources[0],Others,Session,Merge,Error))){AddError(Error);return false;}
 const TArray<UMaterialInterface*> ExpectedMaterials={M0,M0,M1,M2,nullptr};
 auto CheckMerged=[&](){
  bool Good=TestEqual(TEXT("merge consumes two actors"),Count(),1);Good&=TestTrue(TEXT("retained provider/actor identity unchanged"),FindObject<UMeshProviderModifier>(nullptr,*Snapshots[0].Path)==Sources[0]&&Sources[0]->GetOwner()==Snapshots[0].Actor&&Snapshots[0].Actor->GetActorGuid()==Snapshots[0].Guid&&Snapshots[0].Actor->GetPackage()->GetName()==Snapshots[0].PackagePath);
  Good&=TestFalse(TEXT("first consumed actor destroyed"),IsValid(Snapshots[1].Actor));Good&=TestFalse(TEXT("second consumed actor destroyed"),IsValid(Snapshots[2].Actor));
  const auto& Mesh=*Sources[0]->GetMesh();const auto* A=Mesh.Attributes();if(!TestTrue(TEXT("merged mesh attributes"),A&&A->NumUVLayers()==2&&A->HasTangentSpace()&&A->HasPrimaryColors()&&A->HasMaterialID()&&A->NumWeightLayers()==3&&A->NumPolygroupLayers()==3&&Mesh.HasVertexNormals()&&Mesh.HasVertexColors()&&Mesh.HasVertexUVs()))return false;
  Good&=TestEqual(TEXT("no implicit position welding"),Mesh.VertexCount(),12);Good&=TestEqual(TEXT("all source triangles"),Mesh.TriangleCount(),6);
  auto* D=Cast<UDynamicMeshComponent>(Sources[0]->GetDefaultSubobjectByName(TEXT("MeshComponent")));if(!D)return false;Good&=TestEqual(TEXT("first slots retained, later material union"),D->GetNumMaterials(),5);for(int32 I=0;I<5;++I)Good&=TestTrue(TEXT("union effective material object"),D->GetMaterial(I)==ExpectedMaterials[I]);
  const FName WeightNames[]={TEXT("Grass"),TEXT("Mud"),TEXT("Snow")},GroupNames[]={TEXT("Region"),TEXT("Layer"),TEXT("Extra")};for(int32 L=0;L<3;++L){Good&=TestEqual(TEXT("first-seen weight schema"),A->GetWeightLayer(L)->GetName(),WeightNames[L]);Good&=TestEqual(TEXT("first-seen group schema"),A->GetPolygroupLayer(L)->GetName(),GroupNames[L]);}
  TSet<int32> OutputTriangles;for(const auto& S:Snapshots){const auto* Map=Merge.TriangleMaps.Find(S.Path);if(!TestNotNull(TEXT("per-source triangle map"),Map))return false;Good&=TestEqual(TEXT("all source faces mapped"),Map->Num(),2);const auto* O=S.Mesh.Attributes();for(const auto& P:*Map){if(!TestTrue(TEXT("unique valid triangle map"),S.Mesh.IsTriangle(P.Key)&&Mesh.IsTriangle(P.Value)&&!OutputTriangles.Contains(P.Value)))return false;OutputTriangles.Add(P.Value);const auto ST=S.Mesh.GetTriangle(P.Key),DT=Mesh.GetTriangle(P.Value);Good&=TestEqual(TEXT("base group IDs retained"),Mesh.GetTriangleGroup(P.Value),S.Mesh.GetTriangleGroup(P.Key));const int32 ExpectedSlot=&S==&Snapshots[0]?O->GetMaterialID()->GetValue(P.Key):ExpectedMaterials.Find(S.Materials[O->GetMaterialID()->GetValue(P.Key)]);Good&=TestEqual(TEXT("triangle material remaps exactly"),A->GetMaterialID()->GetValue(P.Value),ExpectedSlot);
   for(int32 L=0;L<3;++L){int32 Expected=0;for(int32 K=0;K<O->NumPolygroupLayers();++K)if(O->GetPolygroupLayer(K)->GetName()==GroupNames[L])Expected=O->GetPolygroupLayer(K)->GetValue(P.Key);Good&=TestEqual(TEXT("groups matched by name with missing sentinel"),A->GetPolygroupLayer(L)->GetValue(P.Value),Expected);}
   for(int32 C=0;C<3;++C){Good&=TestTrue(TEXT("world-space geometry preserved across transforms"),Snapshots[0].Transform.TransformPosition(Mesh.GetVertex(DT[C])).Equals(S.Transform.TransformPosition(S.Mesh.GetVertex(ST[C])),1e-5));const auto ExpectedNormal=Snapshots[0].Transform.InverseTransformVectorNoScale(S.Transform.TransformVectorNoScale(FVector(S.Mesh.GetVertexNormal(ST[C]))));Good&=TestTrue(TEXT("legacy normal transformed"),FVector(Mesh.GetVertexNormal(DT[C])).Equals(ExpectedNormal,1e-5));Good&=TestTrue(TEXT("legacy color retained"),Mesh.GetVertexColor(DT[C]).Equals(S.Mesh.GetVertexColor(ST[C]),0));Good&=TestTrue(TEXT("legacy UV retained"),Mesh.GetVertexUV(DT[C]).Equals(S.Mesh.GetVertexUV(ST[C]),0));
    for(int32 L=0;L<3;++L){float Expected=0,Actual=0;for(int32 K=0;K<O->NumWeightLayers();++K)if(O->GetWeightLayer(K)->GetName()==WeightNames[L])O->GetWeightLayer(K)->GetValue(ST[C],&Expected);A->GetWeightLayer(L)->GetValue(DT[C],&Actual);Good&=TestEqual(TEXT("weights matched by name, missing zero"),Actual,Expected);const auto SO=O->GetNormalLayer(L)->GetTriangle(P.Key),DO=A->GetNormalLayer(L)->GetTriangle(P.Value);const auto N=Snapshots[0].Transform.InverseTransformVectorNoScale(S.Transform.TransformVectorNoScale(FVector(O->GetNormalLayer(L)->GetElement(SO[C]))));Good&=TestTrue(TEXT("normal/tangent overlays transformed"),FVector(A->GetNormalLayer(L)->GetElement(DO[C])).Equals(N,1e-5));}
    for(int32 L=0;L<2;++L){const auto SO=O->GetUVLayer(L)->GetTriangle(P.Key),DO=A->GetUVLayer(L)->GetTriangle(P.Value);Good&=TestTrue(TEXT("UV seams survive merge"),A->GetUVLayer(L)->GetElement(DO[C]).Equals(O->GetUVLayer(L)->GetElement(SO[C]),0));}const auto SO=O->PrimaryColors()->GetTriangle(P.Key),DO=A->PrimaryColors()->GetTriangle(P.Value);Good&=TestTrue(TEXT("color corners survive merge"),A->PrimaryColors()->GetElement(DO[C]).Equals(O->PrimaryColors()->GetElement(SO[C]),0));
   }
  }}return Good;};
 TestEqual(TEXT("result retained ID"),Merge.RetainedSourceId,Snapshots[0].Path);TestEqual(TEXT("result consumed count"),Merge.ConsumedSourceIds.Num(),2);TestTrue(TEXT("result consumed IDs preserve explicit order"),Merge.ConsumedSourceIds.Num()==2&&Merge.ConsumedSourceIds[0]==Snapshots[1].Path&&Merge.ConsumedSourceIds[1]==Snapshots[2].Path);
 if(!CheckMerged()||!TestTrue(TEXT("Undo successful merge"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 if(!TestTrue(TEXT("Redo successful merge"),GEditor->RedoTransaction())||!CheckMerged())return false;

 // Exercise actual registered Lua bindings through the production segment runner.
 // Begin with the original three actors after the preceding native Redo proof.
 if(!TestTrue(TEXT("restore originals before runner cases"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 const FString Setup=FString::Printf(TEXT("local level=assert(open_level());local source=assert(open_mesh_terrain_source([[%s]]));local opts={source_ids={[[%s]],[[%s]]}};local actor=[[%s]];"),*Snapshots[0].Path,*Snapshots[1].Path,*Snapshots[2].Path,*Snapshots[0].Actor->GetName());
 auto RunnerFailure=[&](const FString& Script,const TCHAR* Marker){AddExpectedError(Marker,EAutomationExpectedErrorFlags::Contains,1);const auto Result=FNeoLuaState::ExecuteSyncBlocking(Script);if(!TestTrue(FString::Printf(TEXT("runner reaches intentional error %s; actual:%s"),Marker,*Result.Error),!Result.bSuccess&&Result.Error.Contains(Marker))){for(const auto& Trace:Result.Trace)AddError(Trace);return false;}return true;};
 if(!RunnerFailure(Setup+TEXT("assert(level:configure('actor',actor,{label='Runner before merge'}));assert(source:merge(opts));assert(level:configure('actor',actor,{label='Runner later change'}));error('IntentionalMergeRunnerLaterFailure')"),TEXT("IntentionalMergeRunnerLaterFailure")))return false;
 TestEqual(TEXT("later runner mutation rolled back to merge checkpoint"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Runner before merge")));if(!CheckMerged())return false;
 if(!TestTrue(TEXT("runner merge has independent native Undo"),GEditor->UndoTransaction())||!CheckOriginal())return false;TestEqual(TEXT("merge Undo leaves prior runner edit"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Runner before merge")));
 if(!TestTrue(TEXT("prior runner segment independently undoable"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("prior runner Undo restores original label"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
 SetMergeFailureForTest(2);
 const FString FailureScript=Setup+FString::Printf(TEXT("assert(create_asset([[%s]],'Material'));assert(level:configure('actor',actor,{label='Runner before failed merge'}));assert(source:merge(opts)==nil);assert(level:configure('actor',actor,{label='Runner after failed merge'}));error('IntentionalFailedMergeRunnerLaterFailure')"),*RunnerAssetPath);
 const bool FailedRunnerReachedEnd=RunnerFailure(FailureScript,TEXT("IntentionalFailedMergeRunnerLaterFailure"));SetMergeFailureForTest(0);if(!FailedRunnerReachedEnd||!CheckOriginal())return false;
 TestEqual(TEXT("failed merge and later error preserve checkpoint label"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Runner before failed merge")));
 TestNotNull(TEXT("asset created before merge checkpoint survives later error"),FindObject<UMaterial>(nullptr,*RunnerAssetObjectPath));
 if(!TestTrue(TEXT("earlier segment survives automatic merge recovery"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("earlier segment remains next Undo after failed merge and error"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
 {
  FScopedTransaction External(FText::FromString(TEXT("Explicit external transaction merge refusal")));Snapshots[0].Actor->Modify();Snapshots[0].Actor->SetActorLabel(TEXT("External earlier edit"));
  const auto Result=FNeoLuaState::ExecuteSyncBlocking(Setup+TEXT("assert(source:merge(opts)==nil);return 'external-refused'"));
  if(!TestTrue(FString::Printf(TEXT("actual runner refuses externally nested merge:%s"),*Result.Error),!Result.bSuccess&&Result.Error.Contains(TEXT("another editor transaction is active"))))return false;
  TestEqual(TEXT("external earlier edit unchanged by runner refusal"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("External earlier edit")));if(!CheckOriginal())return false;
 }
 if(!TestTrue(TEXT("external transaction remains undoable"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("external Undo restores earlier label"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
 // Register only for this invocation: exercise the real runner's instruction
 // hook without adding a shipped Lua API or throwing across C++ scopes.
 {
  FGuid CallbackTransactionId;int32 CallbackTransactionIndex=INDEX_NONE;bool CallbackReached=false;FString IsolationError;
  auto* Buffer=Cast<UTransBuffer>(GEditor->Trans);
  auto OwnsCallback=[&](){return Buffer&&Buffer->ActiveCount==1&&GUndo&&CallbackTransactionId.IsValid()&&GUndo->GetContext().TransactionId==CallbackTransactionId;};
  ON_SCOPE_EXIT{if(OwnsCallback())GEditor->EndTransaction();};
  const FString Owner=TEXT("NativeMergeIsolationTest_")+FGuid::NewGuid().ToString(EGuidFormats::Digits);
  const auto Registration=FLuaBindingRegistry::Get().RegisterOwned(Owner,Owner,{},FLuaBindingFunc::CreateLambda([&](sol::state& Lua,FLuaSessionData&)
  {
   Lua.set_function("__neostack_test_leave_isolated_transaction",[&](sol::this_state State)
   {
    auto Runner=FNeoLuaState::FindForState(State);
    if(!Runner)return false;
    return Runner->RunIsolatedTransaction(TEXT("Native isolation scope loss test"),[&]()
    {
     CallbackReached=true;CallbackTransactionIndex=GEditor->BeginTransaction(FText::FromString(TEXT("Owned abnormal callback transaction")));
     CallbackTransactionId=GUndo?GUndo->GetContext().TransactionId:FGuid();
     Snapshots[0].Actor->Modify();Snapshots[0].Actor->SetActorLabel(TEXT("Callback edit retained"));
     return true; // Deliberately leave this exact owned transaction open.
    },IsolationError);
   });
  }));
  ON_SCOPE_EXIT{FLuaBindingRegistry::Get().Unregister(Registration.RegistrationId);};
  if(!TestTrue(TEXT("scoped native test binding registered"),Registration.IsValid()))return false;
  // The prior runner-created material's creation was deliberately undone above.
  // Use the still-live fixture material for this independent scope-loss case.
  auto* PreservedAsset=M0;
  const FString PreservedAssetPath=PreservedAsset->GetPathName();
  TStrongObjectPtr<UMaterial> PinPreservedAsset(PreservedAsset);
  if(!TestTrue(TEXT("existing material valid before abnormal callback"),IsValid(PreservedAsset)))return false;
  const bool AssetDirty=PreservedAsset->GetPackage()->IsDirty();
  const TCHAR* HookError=TEXT("Transaction isolation lost; execution stopped and editor history preserved for recovery");
  AddExpectedError(HookError,EAutomationExpectedErrorFlags::Contains,1);
  // The runner finalizes the abandoned root at segment end and says so.
  AddExpectedError(TEXT("left open at the end of the script segment"),EAutomationExpectedErrorFlags::Contains,0);
  const auto Result=FNeoLuaState::ExecuteSyncBlocking(Setup+TEXT("assert(level:configure('actor',actor,{label='Before abnormal callback'}));__neostack_test_leave_isolated_transaction();assert(level:configure('actor',actor,{label='Forbidden later write'}));return 'must not reach'"));
  bool Good=TestTrue(FString::Printf(TEXT("instruction hook stops actual runner: %s"),*Result.Error),!Result.bSuccess&&Result.Error.Contains(HookError));
  Good&=TestTrue(TEXT("callback executed and scope loss reported"),CallbackReached&&IsolationError.Contains(TEXT("unexpected transaction active")));
  // The abandoned root must not outlive the segment: left open it would refuse
  // every later script for the rest of the editor session. The runner commits it
  // (never cancels or undoes), so it is still the next exact Undo record below.
  Good&=TestTrue(TEXT("callback opened its own root"),CallbackTransactionIndex==0&&CallbackTransactionId.IsValid());
  Good&=TestTrue(TEXT("abandoned callback root finalized by the runner"),!GEditor->IsTransactionActive()&&!OwnsCallback());
  Good&=TestEqual(TEXT("next Lua actor write never executed"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Callback edit retained")));
  Good&=TestTrue(TEXT("prior asset identity survives scope loss"),IsValid(PreservedAsset)&&FindObject<UMaterial>(nullptr,*PreservedAssetPath)==PreservedAsset);
  Good&=TestEqual(TEXT("scope loss does not alter prior asset dirty state"),PreservedAsset->GetPackage()->IsDirty(),AssetDirty);
  Good&=TestTrue(TEXT("callback is next exact Undo record"),GEditor->Trans->GetUndoContext(false).TransactionId==CallbackTransactionId);
  if(!Good)return false;
  if(!TestTrue(TEXT("preserved callback edit is undoable"),GEditor->UndoTransaction()))return false;
  TestEqual(TEXT("callback Undo restores earlier checkpoint"),Snapshots[0].Actor->GetActorLabel(),FString(TEXT("Before abnormal callback")));
  if(!TestTrue(TEXT("earlier checkpoint remains independently undoable"),GEditor->UndoTransaction()))return false;
  TestEqual(TEXT("earlier checkpoint Undo restores original label"),Snapshots[0].Actor->GetActorLabel(),OriginalLabel);
  if(!CheckOriginal())return false;
 }
 return true;
}
#endif
