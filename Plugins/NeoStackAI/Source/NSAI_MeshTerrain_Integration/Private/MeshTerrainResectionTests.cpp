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
namespace MeshTerrainResectionTestsPrivate
{
UE::Geometry::FDynamicMesh3 MakeResectionFixture()
{
 using namespace UE::Geometry;
 FDynamicMesh3 Mesh;Mesh.EnableVertexNormals(FVector3f(0,0,1));Mesh.EnableVertexColors(FVector3f(1,1,1));Mesh.EnableVertexUVs(FVector2f::ZeroVector);Mesh.EnableTriangleGroups();Mesh.EnableAttributes();auto* A=Mesh.Attributes();A->SetNumUVLayers(2);A->EnableTangents();A->EnablePrimaryColors();A->EnableMaterialID();A->SetNumWeightLayers(1);A->GetWeightLayer(0)->SetName(TEXT("Grass"));A->SetNumPolygroupLayers(1);A->GetPolygroupLayer(0)->SetName(TEXT("Biome"));
 const FVector3d Positions[]={FVector3d(0,0,0),FVector3d(200,20,20),FVector3d(200,200,40),FVector3d(0,160,60),FVector3d(100,100,10)};
 for(int32 I=0;I<5;++I){const int32 V=Mesh.AppendVertex(Positions[I]);Mesh.SetVertexNormal(V,FVector3f(0,.6f,.8f));Mesh.SetVertexColor(V,FVector3f(.1f*(I+1),.25f,.5f));Mesh.SetVertexUV(V,FVector2f(I*.125f,.625f));const float Weight=.1f*(I+1);A->GetWeightLayer(0)->SetValue(V,&Weight);}
 for(int32 Face=0;Face<4;++Face)
 {
  const int32 T=Mesh.AppendTriangle(Face,(Face+1)%4,4,Face+10);A->GetMaterialID()->SetValue(T,(Face+1)%2);A->GetPolygroupLayer(0)->SetValue(T,50+Face);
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

 Good&=Test.TestTrue(TEXT("native split output is strictly manifold valid"),Part.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly));
 if(!Test.TestTrue(TEXT("partition attributes exist"),Part.HasAttributes()))return false;
 const auto* A=Part.Attributes();const auto* O=Original.Attributes();
 if(!Test.TestTrue(TEXT("legacy per-vertex attribute layouts retained"),Part.HasVertexNormals()&&Part.HasVertexColors()&&Part.HasVertexUVs()))return false;
 if(!Test.TestTrue(TEXT("UV/color/tangent/material/weight layouts retained"),A->NumUVLayers()==2&&A->HasPrimaryColors()&&A->HasTangentSpace()&&A->HasMaterialID()&&A->NumWeightLayers()==1))return false;
 Good&=Test.TestEqual(TEXT("paint weight channel name retained"),A->GetWeightLayer(0)->GetName(),FName(TEXT("Grass")));
 Good&=Test.TestTrue(TEXT("named polygroup schema retained"),A->NumPolygroupLayers()==1&&A->GetPolygroupLayer(0)->GetName()==FName(TEXT("Biome")));
 TSet<int32> Targets;
 for(const auto& Pair:Map)
 {
  if(!Test.TestTrue(TEXT("map IDs identify actual input and output faces"),Original.IsTriangle(Pair.Key)&&Part.IsTriangle(Pair.Value)&&!Targets.Contains(Pair.Value)))return false;Targets.Add(Pair.Value);
  const auto SourceT=Original.GetTriangle(Pair.Key),TargetT=Part.GetTriangle(Pair.Value);Good&=Test.TestEqual(TEXT("named polygroup values retained"),A->GetPolygroupLayer(0)->GetValue(Pair.Value),O->GetPolygroupLayer(0)->GetValue(Pair.Key));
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainResectionTest,"NeoStack.MeshTerrain.SourceResectionAttributesUndoAndRollback",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainResectionTest::RunTest(const FString& Parameters)
{
 using namespace MeshTerrainResectionTestsPrivate;
 using namespace UE::Geometry;
 using namespace UE::MeshPartition;using namespace NSAIMeshTerrainImport;using namespace NSAIMeshTerrainTopology;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: isolated WP fixture flag required"));return true;}
 auto* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;if(!W||!W->GetWorldPartition()||GEditor->PlayWorld)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 auto* LevelPackage=W->PersistentLevel->GetPackage();const bool LevelDirty=LevelPackage->IsDirty();
 auto* Package=CreatePackage(*FString::Printf(TEXT("/Temp/ResectionFixture_%s"),*FGuid::NewGuid().ToString(EGuidFormats::Digits)));TStrongObjectPtr<UMeshPartitionDefinition> Definition(NewObject<UMeshPartitionDefinition>(Package,TEXT("Definition"),RF_Transactional));
 SetCommitFailureAfterSources(-1);SetRollbackDeletionFailure(false);
 ON_SCOPE_EXIT{SetRollbackDeletionFailure(false);SetResectionFailureForTest(0);SetResectionCleanupFailureForTest(false);SetCommitFailureAfterSources(-1);TArray<AActor*> Actors,Terrains;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AMeshPartition>())Terrains.Add(*It);else if(It->FindComponentByClass<UMeshProviderModifier>())Actors.Add(*It);}Actors.Append(Terrains);for(auto* Actor:Actors){auto* P=Actor->GetPackage();if(TestTrue(TEXT("owned resection fixture cleanup"),W->EditorDestroyActor(Actor,true))&&P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(LevelDirty);Package->SetDirtyFlag(false);};
 auto* Material0=NewObject<UMaterial>(Package,TEXT("Material0"));auto* Material1=NewObject<UMaterial>(Package,TEXT("Material1"));
 const FDynamicMesh3 Original=MakeResectionFixture();const FTransform Transform(FRotator(0,90,0),FVector(2500,-1500,300),FVector(2));
 TArray<FSourceSection> Inputs;auto& Input=Inputs.AddDefaulted_GetRef();Input.Mesh=Original;Input.WorldTransform=Transform;Input.Materials={Material0,Material1};
 FLuaSessionData Session;AMeshPartition* Terrain=nullptr;TArray<FString> IDs;FString Error;
 if(!TestTrue(TEXT("resection rich source created"),CommitSources(nullptr,Definition.Get(),MoveTemp(Inputs),TEXT("Resection fixture"),Session,Terrain,IDs,Error))){AddError(Error);return false;}
 auto* Source=FindObject<UMeshProviderModifier>(nullptr,*IDs[0]);if(!TestNotNull(TEXT("source provider"),Source))return false;
 auto* Actor=Source->GetOwner();const FString OriginalId=Source->GetPathName(),ActorPath=Actor->GetPathName(),PackagePath=Actor->GetPackage()->GetName();const FGuid ActorGuid=Actor->GetActorGuid();const FName Grid=Actor->GetRuntimeGrid();Actor->SetIsSpatiallyLoaded(false);Source->SetPriority(12.5);
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 auto Count=[&](){int32 N=0;for(TActorIterator<AActor> It(W);It;++It)if(auto* C=It->FindComponentByClass<UMeshProviderModifier>())if(C->GetAffectedMeshPartition()==Terrain)++N;return N;};
 auto CheckOriginal=[&](){return TestEqual(TEXT("original source count"),Count(),1)&&TestTrue(TEXT("original identity GUID and package retained"),FindObject<UMeshProviderModifier>(nullptr,*OriginalId)==Source&&Actor->GetPathName()==ActorPath&&Actor->GetActorGuid()==ActorGuid&&Actor->GetPackage()->GetName()==PackagePath)&&TestTrue(TEXT("all original geometry restored"),Source->GetMesh()->IsSameAs(Original,Same));};
 auto Clean=[&](){Actor->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(false);};
 auto CheckClean=[&](){return TestFalse(TEXT("source clean"),Actor->GetPackage()->IsDirty())&&TestFalse(TEXT("terrain clean"),Terrain->GetPackage()->IsDirty())&&TestFalse(TEXT("level clean"),LevelPackage->IsDirty());};
 // These world bounds enclose the rotated fan. Its four centroids occupy four
 // distinct X cells (faces 2,1,3,0 by ascending X); triangles cross cell edges.
 const FBox Bounds(FVector(2090,-1510,290),FVector(2510,-1090,430));const FIntVector Cells(4,1,1);
 FResectionResult Result;
 for(const FIntVector Invalid:TArray<FIntVector>{{0,1,1},{-1,1,1},{65,1,1},{8,9,1}}){Clean();TestFalse(TEXT("invalid grid refuses"),ResectionSource(Source,Invalid,Bounds,Session,Result,Error));if(!CheckOriginal()||!CheckClean())return false;}
 for(const FBox Invalid:TArray<FBox>{FBox(ForceInit),FBox(FVector(2200,-1400,300),FVector(2300,-1300,310)),FBox(FVector(2300,-1510,290),FVector(2300,-1090,430))}){Clean();TestFalse(TEXT("invalid or incomplete bounds refuse"),ResectionSource(Source,Cells,Invalid,Session,Result,Error));if(!CheckOriginal()||!CheckClean())return false;}
 Clean();if(!TestTrue(TEXT("one occupied cell succeeds"),ResectionSource(Source,FIntVector(1),Bounds,Session,Result,Error))){AddError(Error);return false;}TestFalse(TEXT("single occupied cell is no-op"),Result.Changed);if(!CheckOriginal()||!CheckClean())return false;
 for(int32 Stage:{1,2}){Clean();SetResectionFailureForTest(Stage);const bool Success=ResectionSource(Source,Cells,Bounds,Session,Result,Error);SetResectionFailureForTest(0);TestFalse(TEXT("injected resection fails"),Success);if(!TestTrue(FString::Printf(TEXT("injected stage reached: %s"),*Error),Error.Contains(Stage==1?TEXT("Injected resection failure after creation"):TEXT("Injected resection failure after retained mesh write"))))return false;if(!CheckOriginal()||!CheckClean())return false;}
 for(int32 Created:{1,2}){Clean();SetCommitFailureAfterSources(Created);const bool Success=ResectionSource(Source,Cells,Bounds,Session,Result,Error);SetCommitFailureAfterSources(-1);TestFalse(TEXT("partial creation compensates"),Success);if(!TestTrue(FString::Printf(TEXT("creation injection reached: %s"),*Error),Error.Contains(TEXT("Injected"))))return false;if(!CheckOriginal()||!CheckClean())return false;}
 const FString PriorLabel=Actor->GetActorLabel();
 {FScopedTransaction Outer(FText::FromString(TEXT("Resection nested compensation")));Actor->Modify();Actor->SetActorLabel(TEXT("Earlier resection edit"));SetResectionFailureForTest(2);TestFalse(TEXT("nested injected failure"),ResectionSource(Source,Cells,Bounds,Session,Result,Error));SetResectionFailureForTest(0);if(!TestTrue(FString::Printf(TEXT("nested injection reached: %s"),*Error),Error.Contains(TEXT("Injected resection failure after retained mesh write"))))return false;TestEqual(TEXT("earlier label survives compensation"),Actor->GetActorLabel(),FString(TEXT("Earlier resection edit")));if(!CheckOriginal())return false;}
 if(!TestTrue(TEXT("earlier transaction remains undoable"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("earlier label Undo"),Actor->GetActorLabel(),PriorLabel);
 Clean();SetResectionFailureForTest(2);SetResectionCleanupFailureForTest(true);
 const bool CleanupSuccess=ResectionSource(Source,Cells,Bounds,Session,Result,Error);SetResectionFailureForTest(0);SetResectionCleanupFailureForTest(false);
 TestFalse(TEXT("incomplete compensation reports failure"),CleanupSuccess);
 if(!TestTrue(FString::Printf(TEXT("cleanup failure reached injected write: %s"),*Error),Error.Contains(TEXT("Injected resection failure after retained mesh write"))&&Error.Contains(TEXT("Undo retained"))))return false;
 TestTrue(TEXT("original full geometry restored despite surviving new source"),Source->GetMesh()->IsSameAs(Original,Same));TestEqual(TEXT("only deliberately retained new source survives compensation"),Count(),2);
 bool SurvivorReported=false;for(TActorIterator<AActor> It(W);It;++It)if(auto* C=It->FindComponentByClass<UMeshProviderModifier>())if(C!=Source&&C->GetAffectedMeshPartition()==Terrain)SurvivorReported=Error.Contains(C->GetPathName());TestTrue(TEXT("incomplete compensation identifies survivor"),SurvivorReported);
 if(!TestTrue(TEXT("incomplete compensation preserves recovery Undo"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 if(!TestTrue(FString::Printf(TEXT("world grid resection succeeds: %s"),*Error),ResectionSource(Source,Cells,Bounds,Session,Result,Error))){AddError(Error);return false;}
 auto CheckParts=[&](){bool Good=TestTrue(TEXT("changed resection retains source ID"),Result.Changed&&Result.RetainedSourceId==OriginalId);Good&=TestEqual(TEXT("four occupied cells"),Result.Sections.Num(),4);Good&=TestEqual(TEXT("exactly three actors added"),Count(),4);if(Result.Sections.Num()!=4)return false;TSet<int32> Faces;
  for(int32 I=0;I<Result.Sections.Num();++I){const auto& Part=Result.Sections[I];auto* C=FindObject<UMeshProviderModifier>(nullptr,*Part.SourceId);if(!TestNotNull(TEXT("output provider exists"),C))return false;Good&=TestTrue(TEXT("lexicographic occupied cell order"),Part.Cell==FIntVector(I,0,0));if(I==0)Good&=TestTrue(TEXT("first occupied cell retains original object"),C==Source);Good&=CheckMapped(*this,Original,*C->GetMesh(),Part.TriangleMap);Good&=TestTrue(TEXT("metadata and transform preserved"),C->GetComponentTransform().Equals(Transform,1e-6)&&C->GetPriority()==12.5&&C->GetOwner()->GetRuntimeGrid()==Grid&&!C->GetOwner()->GetIsSpatiallyLoaded()&&C->GetOwner()->GetAttachParentActor()==Terrain);auto* D=Cast<UDynamicMeshComponent>(C->GetDefaultSubobjectByName(TEXT("MeshComponent")));Good&=TestTrue(TEXT("material slots preserved"),D&&D->GetMaterial(0)==Material0&&D->GetMaterial(1)==Material1);
   for(const auto& Pair:Part.TriangleMap){Good&=TestFalse(TEXT("each face assigned once"),Faces.Contains(Pair.Key));Faces.Add(Pair.Key);const auto T=Original.GetTriangle(Pair.Key);const FVector Center=Transform.TransformPosition((Original.GetVertex(T.A)+Original.GetVertex(T.B)+Original.GetVertex(T.C))/3.0);const int32 Expected=FMath::Clamp(FMath::FloorToInt((Center.X-Bounds.Min.X)/(Bounds.Max.X-Bounds.Min.X)*4),0,3);Good&=TestEqual(TEXT("whole triangles classified by world centroid"),Part.Cell.X,Expected);}}
  return Good&&TestEqual(TEXT("all authored faces covered"),Faces.Num(),4);};
 if(!CheckParts())return false;
 TMap<FString,FGuid> NewGuids;TMap<FString,FString> NewPackages;for(const auto& Part:Result.Sections){auto* C=FindObject<UMeshProviderModifier>(nullptr,*Part.SourceId);NewGuids.Add(Part.SourceId,C->GetOwner()->GetActorGuid());NewPackages.Add(Part.SourceId,C->GetOwner()->GetPackage()->GetName());}
 if(!TestTrue(TEXT("Undo resection"),GEditor->UndoTransaction())||!CheckOriginal())return false;
 if(!TestTrue(TEXT("Redo resection"),GEditor->RedoTransaction())||!CheckParts())return false;
 for(const auto& Part:Result.Sections){auto* C=FindObject<UMeshProviderModifier>(nullptr,*Part.SourceId);TestTrue(TEXT("Redo preserves actor GUID and package"),C->GetOwner()->GetActorGuid()==NewGuids[Part.SourceId]&&C->GetOwner()->GetPackage()->GetName()==NewPackages[Part.SourceId]);}
 // Independent small boundary fixtures share the existing terrain and cleanup.
 auto AppendFixture=[&](const FDynamicMesh3& Mesh)->UMeshProviderModifier*{TArray<FSourceSection> Staged;auto& S=Staged.AddDefaulted_GetRef();S.Mesh=Mesh;S.WorldTransform=FTransform::Identity;TArray<FString> Added;AMeshPartition* Existing=nullptr;if(!CommitSources(Terrain,nullptr,MoveTemp(Staged),TEXT("Resection boundary fixture"),Session,Existing,Added,Error)){AddError(Error);return nullptr;}auto* Created=Added.Num()==1?FindObject<UMeshProviderModifier>(nullptr,*Added[0]):nullptr;if(!Created)return nullptr;FDynamicMesh3 Expected=Mesh;Expected.EnableTriangleGroups();Expected.EnableAttributes();Expected.Attributes()->EnableMaterialID();FDynamicMesh3::FMeshDifferenceInfo Diff;const bool Exact=Created->GetMesh()->IsSameAs(Expected,Same,Diff);if(!TestTrue(FString::Printf(TEXT("native creation preserves geometry plus required UDynamicMesh invariants; reason=%d detail=%s id=%d other=%d"),int32(Diff.Reason),*Diff.Detail,Diff.ID,Diff.OtherID),Exact))return nullptr;return Created;};
 FDynamicMesh3 Boundary;
 for(int32 X=0;X<3;++X){const int32 A=Boundary.AppendVertex(FVector3d(X,0,0)),B=Boundary.AppendVertex(FVector3d(X,1,0)),C=Boundary.AppendVertex(FVector3d(X,0,1));Boundary.AppendTriangle(A,B,C);}
 auto* BoundarySource=AppendFixture(Boundary);if(!TestNotNull(TEXT("boundary fixture created"),BoundarySource))return false;
 Boundary=*BoundarySource->GetMesh();
 const FBox BoundaryBounds(FVector(0,0,0),FVector(2,1,1));
 for(int32 Width:{2,4})
 {
  FResectionResult BoundaryResult;if(!TestTrue(FString::Printf(TEXT("exact boundary partition: %s"),*Error),ResectionSource(BoundarySource,FIntVector(Width,1,1),BoundaryBounds,Session,BoundaryResult,Error))){AddError(Error);return false;}
  TestEqual(TEXT("empty cells produce no section"),BoundaryResult.Sections.Num(),Width==2?2:3);
  TSet<int32> Seen;for(const auto& Part:BoundaryResult.Sections)for(const auto& Pair:Part.TriangleMap){Seen.Add(Pair.Key);const int32 Expected=Pair.Key==0?0:(Pair.Key==1?Width/2:Width-1);TestEqual(TEXT("minimum, internal boundary and maximum classify exactly"),Part.Cell.X,Expected);}
  TestEqual(TEXT("boundary fixture all faces mapped"),Seen.Num(),3);
  if(!TestTrue(TEXT("Undo boundary partition"),GEditor->UndoTransaction()))return false;
  TestTrue(TEXT("boundary original fully restored"),BoundarySource->GetMesh()->IsSameAs(Boundary,Same));
 }
 // Reverse authored order differs from occupied-cell order, including ties in
 // X and Y. Empty origin cell must not steal retained-source identity.
 const FIntVector AuthoredCells[]={FIntVector(1,1,1),FIntVector(1,1,0),FIntVector(1,0,1),FIntVector(0,1,1)};
 FDynamicMesh3 Spatial;
 for(const auto& Cell:AuthoredCells){const FVector3d P(Cell.X+.25,Cell.Y+.25,Cell.Z+.25);const int32 A=Spatial.AppendVertex(P),B=Spatial.AppendVertex(P+FVector3d(.1,0,0)),C=Spatial.AppendVertex(P+FVector3d(0,.1,.1));Spatial.AppendTriangle(A,B,C);}
 auto* SpatialSource=AppendFixture(Spatial);if(!TestNotNull(TEXT("XYZ fixture created"),SpatialSource))return false;
 Spatial=*SpatialSource->GetMesh();
 const FString SpatialId=SpatialSource->GetPathName();FResectionResult SpatialResult;
 if(!TestTrue(TEXT("XYZ grid succeeds"),ResectionSource(SpatialSource,FIntVector(2,2,2),FBox(FVector::ZeroVector,FVector(2)),Session,SpatialResult,Error))){AddError(Error);return false;}
 TestEqual(TEXT("only four occupied XYZ cells emitted"),SpatialResult.Sections.Num(),4);
 const FIntVector OrderedCells[]={FIntVector(0,1,1),FIntVector(1,0,1),FIntVector(1,1,0),FIntVector(1,1,1)};
 if(SpatialResult.Sections.Num()!=4)return false;
 for(int32 I=0;I<4;++I){const auto& Part=SpatialResult.Sections[I];TestTrue(TEXT("lexicographic X/Y/Z tie ordering"),Part.Cell==OrderedCells[I]);TestEqual(TEXT("one whole authored triangle per XYZ cell"),Part.TriangleMap.Num(),1);TestTrue(TEXT("reverse authored triangle assigned to hard-coded XYZ cell"),Part.TriangleMap.Contains(3-I));if(I==0)TestTrue(TEXT("first occupied non-origin cell retains source identity"),Part.SourceId==SpatialId&&FindObject<UMeshProviderModifier>(nullptr,*Part.SourceId)==SpatialSource);}
 if(!TestTrue(TEXT("Undo XYZ grid"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("XYZ original restored"),SpatialSource->GetMesh()->IsSameAs(Spatial,Same));
 FDynamicMesh3 Flat;const int32 FA=Flat.AppendVertex(FVector3d(0,0,7)),FB=Flat.AppendVertex(FVector3d(1,0,7)),FC=Flat.AppendVertex(FVector3d(0,1,7));Flat.AppendTriangle(FA,FB,FC);const int32 Unused=Flat.AppendVertex(FVector3d(.75,.75,7));
 auto* FlatSource=AppendFixture(Flat);if(!TestNotNull(TEXT("flat fixture with unused vertex created"),FlatSource))return false;
 Flat=*FlatSource->GetMesh();
 const FBox FlatBounds(FVector(0,0,7),FVector(1,1,7));auto* FlatPackage=FlatSource->GetOwner()->GetPackage();FlatPackage->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);LevelPackage->SetDirtyFlag(false);
 FResectionResult FlatResult;if(!TestTrue(TEXT("flat bound valid with one cell on flat axis"),ResectionSource(FlatSource,FIntVector(1),FlatBounds,Session,FlatResult,Error))){AddError(Error);return false;}
 TestFalse(TEXT("flat one-cell operation is unchanged"),FlatResult.Changed);TestEqual(TEXT("no-op emits one occupied cell"),FlatResult.Sections.Num(),1);
 if(FlatResult.Sections.Num()==1){TestEqual(TEXT("no-op source identity"),FlatResult.Sections[0].SourceId,FlatSource->GetPathName());TestEqual(TEXT("no-op identity map count"),FlatResult.Sections[0].TriangleMap.Num(),1);TestTrue(TEXT("no-op triangle identity map"),FlatResult.Sections[0].TriangleMap.Contains(0)&&FlatResult.Sections[0].TriangleMap[0]==0);}
 TestTrue(TEXT("no-op preserves unused vertex and every original ID"),FlatSource->GetMesh()->IsVertex(Unused)&&FlatSource->GetMesh()->IsSameAs(Flat,Same));
 TestFalse(TEXT("flat axis subdivision refuses"),ResectionSource(FlatSource,FIntVector(1,1,2),FlatBounds,Session,FlatResult,Error));TestTrue(TEXT("flat refusal preserves source"),FlatSource->GetMesh()->IsSameAs(Flat,Same));
 TestFalse(TEXT("flat no-op/refusal leave source clean"),FlatPackage->IsDirty());TestFalse(TEXT("flat no-op/refusal leave terrain clean"),Terrain->GetPackage()->IsDirty());TestFalse(TEXT("flat no-op/refusal leave level clean"),LevelPackage->IsDirty());
 return true;
}
#endif
