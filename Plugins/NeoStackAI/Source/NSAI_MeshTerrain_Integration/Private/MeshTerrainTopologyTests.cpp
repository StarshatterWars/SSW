#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshTerrainEditBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/Material.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace MeshTerrainTopologyTestsPrivate
{
UE::Geometry::FDynamicMesh3 MakeSplitFixture()
{
 using namespace UE::Geometry;
 FDynamicMesh3 Mesh;Mesh.EnableVertexNormals(FVector3f(0,0,1));Mesh.EnableVertexColors(FVector3f(1,1,1));Mesh.EnableVertexUVs(FVector2f::ZeroVector);Mesh.EnableTriangleGroups();Mesh.EnableAttributes();auto* A=Mesh.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(1);A->GetWeightLayer(0)->SetName(TEXT("Grass"));
 const FVector3d Positions[]={FVector3d(0,0,0),FVector3d(200,0,20),FVector3d(200,200,40),FVector3d(0,200,60),FVector3d(100,100,10)};
 for(int32 I=0;I<5;++I){const int32 V=Mesh.AppendVertex(Positions[I]);Mesh.SetVertexNormal(V,FVector3f(0,.6f,.8f));Mesh.SetVertexColor(V,FVector3f(.1f*(I+1),.25f,.5f));Mesh.SetVertexUV(V,FVector2f(I*.125f,.625f));const float Weight=.1f*(I+1);A->GetWeightLayer(0)->SetValue(V,&Weight);}
 for(int32 Face=0;Face<4;++Face)
 {
  const int32 T=Mesh.AppendTriangle(Face,(Face+1)%4,4,Face+10);A->GetMaterialID()->SetValue(T,(Face+1)%2);
  FIndex3i UV0,UV1,N,TX,TY,C;
  const FVector3f Normal=Face%2?FVector3f(0,.6f,.8f):FVector3f(.6f,0,.8f);
  const FVector3f Tangent=Face%2?FVector3f(1,0,0):FVector3f(.8f,0,-.6f);
  const FVector3f Bitangent=Face%2?FVector3f(0,.8f,-.6f):FVector3f(0,1,0);
  for(int32 Corner=0;Corner<3;++Corner)
  {
   UV0[Corner]=A->GetUVLayer(0)->AppendElement(FVector2f(Face*.2f,Corner*.25f));UV1[Corner]=A->GetUVLayer(1)->AppendElement(FVector2f(Corner*.125f,Face*.15f));
   N[Corner]=A->PrimaryNormals()->AppendElement(Normal);TX[Corner]=A->PrimaryTangents()->AppendElement(Tangent);TY[Corner]=A->PrimaryBiTangents()->AppendElement(Bitangent);
   C[Corner]=A->PrimaryColors()->AppendElement(FVector4f(.1f*(Face+1),.2f*(Corner+1),.3f,.75f));
  }
  A->GetUVLayer(0)->SetTriangle(T,UV0);A->GetUVLayer(1)->SetTriangle(T,UV1);A->PrimaryNormals()->SetTriangle(T,N);A->PrimaryTangents()->SetTriangle(T,TX);A->PrimaryBiTangents()->SetTriangle(T,TY);A->PrimaryColors()->SetTriangle(T,C);
 }
 return Mesh;
}
bool CheckMapped(FAutomationTestBase& Test,const UE::Geometry::FDynamicMesh3& Original,const UE::Geometry::FDynamicMesh3& Part,const TMap<int32,int32>& Map)
{
 using namespace UE::Geometry;
 bool Good=Test.TestEqual(TEXT("map covers every output triangle"),Map.Num(),Part.TriangleCount());
 Good&=Test.TestEqual(TEXT("point-shared triangles get independent center vertices"),Part.VertexCount(),6);
 Good&=Test.TestTrue(TEXT("native split output is strictly manifold valid"),Part.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
 if(!Test.TestTrue(TEXT("partition attributes exist"),Part.HasAttributes()))return false;
 const auto* A=Part.Attributes();const auto* O=Original.Attributes();
 if(!Test.TestTrue(TEXT("legacy per-vertex attribute layouts retained"),Part.HasVertexNormals()&&Part.HasVertexColors()&&Part.HasVertexUVs()))return false;
 if(!Test.TestTrue(TEXT("UV/color/tangent/material/weight layouts retained"),A->NumUVLayers()==2&&A->HasPrimaryColors()&&A->HasTangentSpace()&&A->HasMaterialID()&&A->NumWeightLayers()==1))return false;
 Good&=Test.TestEqual(TEXT("paint weight channel name retained"),A->GetWeightLayer(0)->GetName(),FName(TEXT("Grass")));
 TSet<int32> Targets;
 for(const auto& Pair:Map)
 {
  if(!Test.TestTrue(TEXT("map IDs identify actual input and output faces"),Original.IsTriangle(Pair.Key)&&Part.IsTriangle(Pair.Value)&&!Targets.Contains(Pair.Value)))return false;Targets.Add(Pair.Value);
  const auto SourceT=Original.GetTriangle(Pair.Key),TargetT=Part.GetTriangle(Pair.Value);
  Good&=Test.TestEqual(TEXT("triangle group retained"),Part.GetTriangleGroup(Pair.Value),Original.GetTriangleGroup(Pair.Key));Good&=Test.TestEqual(TEXT("material mapping retained"),A->GetMaterialID()->GetValue(Pair.Value),O->GetMaterialID()->GetValue(Pair.Key));
  for(int32 Corner=0;Corner<3;++Corner)
  {
   Good&=Test.TestTrue(TEXT("legacy vertex normal retained"),Part.GetVertexNormal(TargetT[Corner]).Equals(Original.GetVertexNormal(SourceT[Corner]),0));Good&=Test.TestTrue(TEXT("legacy vertex color retained"),Part.GetVertexColor(TargetT[Corner]).Equals(Original.GetVertexColor(SourceT[Corner]),0));Good&=Test.TestTrue(TEXT("legacy vertex UV retained"),Part.GetVertexUV(TargetT[Corner]).Equals(Original.GetVertexUV(SourceT[Corner]),0));
   Good&=Test.TestTrue(TEXT("mapped vertex positions and winding retained"),Part.GetVertex(TargetT[Corner]).Equals(Original.GetVertex(SourceT[Corner]),0));float Weight=0,SourceWeight=0;A->GetWeightLayer(0)->GetValue(TargetT[Corner],&Weight);O->GetWeightLayer(0)->GetValue(SourceT[Corner],&SourceWeight);Good&=Test.TestEqual(TEXT("paint weights retained across duplicated boundary vertices"),Weight,SourceWeight);
   for(int32 Layer=0;Layer<2;++Layer){const auto S=O->GetUVLayer(Layer)->GetTriangle(Pair.Key),D=A->GetUVLayer(Layer)->GetTriangle(Pair.Value);Good&=Test.TestTrue(TEXT("each UV corner including seams retained"),A->GetUVLayer(Layer)->GetElement(D[Corner]).Equals(O->GetUVLayer(Layer)->GetElement(S[Corner]),0));}
   for(int32 Layer=0;Layer<3;++Layer){const auto* SourceOverlay=O->GetNormalLayer(Layer);const auto* TargetOverlay=A->GetNormalLayer(Layer);const auto S=SourceOverlay->GetTriangle(Pair.Key),D=TargetOverlay->GetTriangle(Pair.Value);Good&=Test.TestTrue(TEXT("normal tangent and bitangent corners retained"),TargetOverlay->GetElement(D[Corner]).Equals(SourceOverlay->GetElement(S[Corner]),0));}
   const auto S=O->PrimaryColors()->GetTriangle(Pair.Key),D=A->PrimaryColors()->GetTriangle(Pair.Value);Good&=Test.TestTrue(TEXT("linear color corners retained"),A->PrimaryColors()->GetElement(D[Corner]).Equals(O->PrimaryColors()->GetElement(S[Corner]),0));
  }
 }
 return Good;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainSplitTest,"NeoStack.MeshTerrain.SourceSplitAttributesUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainSplitTest::RunTest(const FString& Parameters)
{
 using namespace MeshTerrainTopologyTestsPrivate;
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;using namespace NSAIMeshTerrainTopology;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: isolated WP fixture flag required"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 auto* LevelPackage=W->PersistentLevel->GetPackage();const bool LevelDirty=LevelPackage->IsDirty();
 auto* Package=CreatePackage(*FString::Printf(TEXT("/Temp/SplitFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));
 AActor* ForeignParent=nullptr;
 ON_SCOPE_EXIT
 {
  SetSplitFailureForTest(0);SetSplitCleanupFailureForTest(false);
  TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())Actors.Add(*It);}
  if(IsValid(ForeignParent))Actors.Add(ForeignParent);Actors.Append(Terrains);for(auto* Actor:Actors){auto* P=Actor->GetPackage();if(TestTrue(TEXT("owned topology fixture actor cleanup"),W->EditorDestroyActor(Actor,true))&&P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(LevelDirty);Package->SetDirtyFlag(false);
 };
 auto* Material0=NewObject<UMaterial>(Package,TEXT("Material0"));auto* Material1=NewObject<UMaterial>(Package,TEXT("Material1"));
 const FDynamicMesh3 Original=MakeSplitFixture();const FTransform Transform(FRotator(0,30,0),FVector(2500,-1500,300),FVector(2));
 TArray<FSourceSection> Sections;auto& Section=Sections.AddDefaulted_GetRef();Section.Mesh=Original;Section.WorldTransform=Transform;Section.Materials={Material0,Material1};
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;TArray<FString> IDs;FString Error;
 if(!TestTrue(TEXT("rich topology fixture created"),CommitSources(nullptr,Definition.Get(),MoveTemp(Sections),TEXT("Split attribute fixture"),Session,Terrain,IDs,Error))){AddError(Error);return false;}
 auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!TestNotNull(TEXT("source provider"),Source))return false;
 const FString OriginalId=Source->GetPathName();auto* SourceActor=Source->GetOwner();
 if(!TestEqual(TEXT("native base owner has canonical terrain attachment"),SourceActor->GetAttachParentActor(),static_cast<AActor*>(Terrain)))return false;Source->SetPriority(12.5);
 const FName FixtureGrid=SourceActor->GetRuntimeGrid();if(!TestTrue(TEXT("plain source can change spatial-loading flag"),SourceActor->CanChangeIsSpatiallyLoadedFlag()))return false;SourceActor->SetRuntimeGrid(FixtureGrid);SourceActor->SetIsSpatiallyLoaded(false);
 auto* SourcePackage=SourceActor->GetPackage();auto* TerrainPackage=Terrain->GetPackage();
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 auto Count=[&](){int32 N=0;for(TActorIterator<AActor> It(W);It;++It)if(auto* C=It->FindComponentByClass<UMeshProviderModifier>())if(C->GetAffectedMeshPartition()==Terrain)++N;return N;};const int32 OriginalCount=Count();
 auto CheckOriginal=[&](){return TestTrue(TEXT("original provider identity retained"),FindObject<UMeshProviderModifier>(nullptr,*OriginalId)==Source)&&TestTrue(TEXT("full original geometry restored"),Source->GetMesh()->IsSameAs(Original,Same))&&TestTrue(TEXT("original world transform retained"),Source->GetComponentTransform().Equals(Transform,1e-6))&&TestEqual(TEXT("original runtime grid retained"),SourceActor->GetRuntimeGrid(),FixtureGrid)&&TestFalse(TEXT("original spatial-loading setting retained"),SourceActor->GetIsSpatiallyLoaded())&&TestEqual(TEXT("original priority retained"),Source->GetPriority(),12.5)&&TestEqual(TEXT("canonical terrain attachment retained"),SourceActor->GetAttachParentActor(),static_cast<AActor*>(Terrain));};
 auto Clean=[&](){SourcePackage->SetDirtyFlag(false);TerrainPackage->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(false);};
 auto CheckClean=[&](){return TestFalse(TEXT("source package clean after refused split"),SourcePackage->IsDirty())&&TestFalse(TEXT("terrain package clean after refused split"),TerrainPackage->IsDirty())&&TestFalse(TEXT("level package clean after refused split"),LevelPackage->IsDirty());};
 FSplitResult Split;
 const double OriginalPriority=Source->GetPriority();Source->SetPriority(std::numeric_limits<double>::quiet_NaN());Clean();TestFalse(TEXT("nonfinite priority refuses before mutation"),SplitSource(Source,{0,2},TEXT("Bad priority"),Session,Split,Error));TestTrue(TEXT("priority refusal leaves original NaN unchanged"),FMath::IsNaN(Source->GetPriority()));if(!CheckClean())return false;TestEqual(TEXT("priority refusal creates no actor"),Count(),OriginalCount);Source->SetPriority(OriginalPriority);
 // Native registration attaches base actors to their terrain. Only a foreign
 // parent is unsupported; give the owned plain parent a static scene root.
 ForeignParent=W->SpawnActor<AActor>();if(!TestNotNull(TEXT("foreign attachment fixture"),ForeignParent))return false;
 auto* ParentRoot=NewObject<USceneComponent>(ForeignParent,NAME_None,RF_Transactional);ParentRoot->SetMobility(EComponentMobility::Static);ForeignParent->AddInstanceComponent(ParentRoot);ForeignParent->SetRootComponent(ParentRoot);ParentRoot->RegisterComponent();
 if(!TestTrue(TEXT("attach source to foreign parent preserving world transform"),SourceActor->AttachToActor(ForeignParent,FAttachmentTransformRules::KeepWorldTransform)))return false;
 Clean();TestFalse(TEXT("foreign-parent actor source refuses"),SplitSource(Source,{0,2},TEXT("Attached source"),Session,Split,Error));TestEqual(TEXT("refusal preserves foreign source attachment"),SourceActor->GetAttachParentActor(),ForeignParent);if(!CheckClean())return false;TestEqual(TEXT("attachment refusal creates no actor"),Count(),OriginalCount);SourceActor->AttachToActor(Terrain,FAttachmentTransformRules::KeepWorldTransform);if(!CheckOriginal())return false;
 // Component import/split accepts positive uniform scale; unsafe transforms refuse.
 SourceActor->SetActorScale3D(FVector(1,2,1));Clean();TestFalse(TEXT("nonuniform split source refuses"),SplitSource(Source,{0,2},TEXT("Unsafe transform"),Session,Split,Error));TestEqual(TEXT("nonuniform refusal creates no actor"),Count(),OriginalCount);if(!CheckClean())return false;SourceActor->SetActorScale3D(FVector(2));

 // Opposite fan faces exercise native bow-tie splitting while preserving attributes.
 for(const TArray<int32>& Invalid:TArray<TArray<int32>>{{},{0,1,2,3},{0,0},{-1},{99}}){Clean();TestFalse(TEXT("invalid subset refuses"),SplitSource(Source,Invalid,TEXT("Rejected"),Session,Split,Error));if(!CheckOriginal()||!CheckClean())return false;TestEqual(TEXT("invalid subset creates no actor"),Count(),OriginalCount);}
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::math);NSAIMeshTerrainEdit::BindLua(Lua,Session);Lua["source_path"]=TCHAR_TO_UTF8(*OriginalId);
 Clean();auto LuaResult=Lua.safe_script("local s=assert(open_mesh_terrain_source(source_path));assert(s:split({triangle_ids={0.5}})==nil);assert(s:split({triangle_ids={0/0}})==nil);assert(s:split({triangle_ids='bad'})==nil);assert(s:split({triangle_ids={0},unknown=true})==nil)",sol::script_pass_on_error);if(!LuaResult.valid()){sol::error E=LuaResult;AddError(UTF8_TO_TCHAR(E.what()));return false;}if(!CheckOriginal()||!CheckClean())return false;
 for(int32 Stage:{1,2})
 {
  Clean();TSet<UPackage*> PackagesBefore;for(TObjectIterator<UPackage> It;It;++It)PackagesBefore.Add(*It);
  SetSplitFailureForTest(Stage);const bool Success=SplitSource(Source,{0,2},TEXT("Injected split"),Session,Split,Error);SetSplitFailureForTest(0);
  TestFalse(TEXT("injected post-write failure returns false"),Success);if(!TestTrue(FString::Printf(TEXT("injection stage%d reached; actual error: %s"),Stage,*Error),Error.Contains(Stage==1?TEXT("Injected split failure after creation"):TEXT("Injected split failure after retained mesh write"))))return false;if(!CheckOriginal()||!CheckClean())return false;TestEqual(TEXT("compensation leaves original actor count"),Count(),OriginalCount);
  for(TObjectIterator<UPackage> It;It;++It)if(!PackagesBefore.Contains(*It)&&It->GetName().Contains(TEXT("/__ExternalActors__/")))TestFalse(TEXT("owned compensated external actor package clean"),It->IsDirty());
 }
 const FString LabelBefore=SourceActor->GetActorLabel();
 {
  FScopedTransaction Outer(FText::FromString(TEXT("Topology nested rollback test")));SourceActor->Modify();SourceActor->SetActorLabel(TEXT("Earlier outer edit"));SetSplitFailureForTest(2);TestFalse(TEXT("nested split failure"),SplitSource(Source,{0,2},TEXT("Nested rejected split"),Session,Split,Error));SetSplitFailureForTest(0);if(!TestTrue(FString::Printf(TEXT("nested injection reached retained write; actual error: %s"),*Error),Error.Contains(TEXT("Injected split failure after retained mesh write"))))return false;TestEqual(TEXT("compensation preserves earlier outer edit"),SourceActor->GetActorLabel(),FString(TEXT("Earlier outer edit")));if(!CheckOriginal())return false;
 }
 if(!TestTrue(TEXT("outer Undo survives nested failure"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("outer Undo restores earlier label"),SourceActor->GetActorLabel(),LabelBefore);if(!CheckOriginal())return false;
 // Incomplete compensation must retain the owned survivor and its Undo record.
 Clean();SetSplitFailureForTest(2);SetSplitCleanupFailureForTest(true);
 const bool CleanupFailureSuccess=SplitSource(Source,{0,2},TEXT("Retained cleanup survivor"),Session,Split,Error);
 SetSplitFailureForTest(0);SetSplitCleanupFailureForTest(false);
 TestFalse(TEXT("failed cleanup reports failure"),CleanupFailureSuccess);if(!TestTrue(FString::Printf(TEXT("cleanup failure follows retained write; actual error: %s"),*Error),Error.Contains(TEXT("Injected split failure after retained mesh write"))))return false;if(!CheckOriginal())return false;
 TestEqual(TEXT("failed deletion retains exactly one owned survivor"),Count(),OriginalCount+1);
 if(!TestFalse(TEXT("survivor ID remains available"),Split.NewSourceId.IsEmpty()))return false;
 auto* Survivor=FindObject<UMeshProviderModifier>(nullptr,*Split.NewSourceId);if(!TestNotNull(TEXT("owned survivor is discoverable"),Survivor))return false;
 TestTrue(TEXT("failure explains retained source and Undo"),Error.Contains(Split.NewSourceId)&&Error.Contains(TEXT("Undo retained")));
 if(!TestTrue(TEXT("Undo retained after incomplete compensation"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 TestEqual(TEXT("Undo removes owned compensation survivor"),Count(),OriginalCount);
 if(!TestTrue(TEXT("valid split succeeds"),SplitSource(Source,{0,2},TEXT("Selected source half"),Session,Split,Error))){AddError(Error);return false;}
 const FString NewId=Split.NewSourceId;TestEqual(TEXT("returned original ID"),Split.OriginalSourceId,OriginalId);TestEqual(TEXT("split creates exactly one source actor"),Count(),OriginalCount+1);
 auto CheckParts=[&](){auto* Added=FindObject<UMeshProviderModifier>(nullptr,*NewId);if(!TestNotNull(TEXT("new source provider"),Added))return false;bool Good=TestTrue(TEXT("original actor object retained"),Source->GetOwner()==SourceActor)&&CheckMapped(*this,Original,*Source->GetMesh(),Split.RetainedTriangleMap)&&CheckMapped(*this,Original,*Added->GetMesh(),Split.NewTriangleMap);Good&=TestTrue(TEXT("new source same terrain"),Added->GetAffectedMeshPartition()==Terrain);Good&=TestEqual(TEXT("nondefault priority copied"),Added->GetPriority(),12.5);Good&=TestEqual(TEXT("new source canonical terrain attachment"),Added->GetOwner()->GetAttachParentActor(),static_cast<AActor*>(Terrain));Good&=TestEqual(TEXT("new source runtime grid copied"),Added->GetOwner()->GetRuntimeGrid(),FixtureGrid);Good&=TestFalse(TEXT("new source spatial-loading setting copied"),Added->GetOwner()->GetIsSpatiallyLoaded());Good&=TestTrue(TEXT("source runtime metadata unchanged by split/Redo"),SourceActor->GetRuntimeGrid()==FixtureGrid&&!SourceActor->GetIsSpatiallyLoaded());Good&=TestTrue(TEXT("new source same world transform"),Added->GetComponentTransform().Equals(Transform,1e-6));for(auto* Part:{Source,Added}){auto* D=Cast<UDynamicMeshComponent>(Part->GetDefaultSubobjectByName(TEXT("MeshComponent")));if(!TestNotNull(TEXT("source material component"),D))return false;Good&=TestTrue(TEXT("both material slots retained"),D->GetMaterial(0)==Material0&&D->GetMaterial(1)==Material1);}return Good;};
 TestTrue(TEXT("selected mapping contains exactly chosen faces"),Split.NewTriangleMap.Num()==2&&Split.NewTriangleMap.Contains(0)&&Split.NewTriangleMap.Contains(2));TestTrue(TEXT("retained mapping contains remaining faces"),Split.RetainedTriangleMap.Num()==2&&Split.RetainedTriangleMap.Contains(1)&&Split.RetainedTriangleMap.Contains(3));
 if(!CheckParts())return false;if(!TestTrue(TEXT("Undo split"),GEditor->UndoTransaction())||!CheckOriginal())return false;TestEqual(TEXT("Undo removes added actor"),Count(),OriginalCount);
 if(!TestTrue(TEXT("Redo split"),GEditor->RedoTransaction())||!CheckParts())return false;TestEqual(TEXT("Redo restores one added actor"),Count(),OriginalCount+1);
 return true;
}
#endif
