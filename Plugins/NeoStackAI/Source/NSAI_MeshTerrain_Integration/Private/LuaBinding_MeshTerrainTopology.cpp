#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainWeldBinding.h"
#include "MeshTerrainHoleFillBinding.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainConversionBinding.h"
#include "MeshTerrainImportBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMeshEditor.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainTopology
{
namespace
{
#if WITH_DEV_AUTOMATION_TESTS
int32 FailureStage=0;
bool FailCleanup=false;
int32 ResectionFailureStage=0;
bool FailResectionCleanup=false;
bool FailSourceEdit=false;
#endif
bool ValidateOwnership(AActor* Actor,UE::MeshPartition::AMeshPartition* Terrain,FString& Error)
{
 if(Actor->GetClass()!=AActor::StaticClass()){Error=TEXT("Split source owner must be plain Engine.Actor, got ")+Actor->GetClass()->GetPathName();return false;}
 // Base OnRegister canonically attaches the owner to its affected terrain.
 if(Actor->GetAttachParentActor()&&Actor->GetAttachParentActor()!=Terrain){Error=TEXT("Split source has a foreign parent actor: ")+Actor->GetAttachParentActor()->GetPathName();return false;}
 if(Actor->HasDataLayers()){Error=TEXT("Split source has resolved data-layer membership");return false;}
 auto* Property=FindFProperty<FArrayProperty>(AActor::StaticClass(),AActor::GetDataLayerAssetsPropertyName());
 if(!Property){Error=TEXT("Native Actor.DataLayerAssets array schema unavailable");return false;}
 FScriptArrayHelper Values(Property,Property->ContainerPtrToValuePtr<void>(Actor));
 if(Values.Num()>0){Error=TEXT("Split source has authored DataLayerAssets references (including unresolved assets)");return false;}
 if(Actor->HasContentBundle()){Error=TEXT("Split source belongs to a content bundle");return false;}
 if(Actor->GetExternalDataLayerAsset()){Error=TEXT("Split source belongs to an external data layer");return false;}
 return true;
}
struct FDirtySnapshot
{
 TMap<UPackage*,bool> Values;
 void Add(UObject* O){if(O)for(UPackage* P:{O->GetPackage(),O->GetOutermost()})if(P&&!Values.Contains(P))Values.Add(P,P->IsDirty());}
 void Restore()const{for(const auto& P:Values)P.Key->SetDirtyFlag(P.Value);}
};
bool ExtractTriangles(const UE::Geometry::FDynamicMesh3& Source,const TArray<int32>& IDs,UE::Geometry::FDynamicMesh3& Out,TMap<int32,int32>& Map,FString& Error)
{
 using namespace UE::Geometry;
 Out.EnableMatchingAttributes(Source);
 FDynamicMeshEditor Editor(&Out);FMeshIndexMappings Mappings;FDynamicMeshEditResult Changes;
 Editor.AppendTriangles(&Source,IDs,Mappings,Changes,true);
 if(Out.TriangleCount()!=IDs.Num()){Error=TEXT("Native triangle extraction count mismatch");return false;}
 for(int32 ID:IDs)
 {
  const int32 NewID=Mappings.GetNewTriangle(ID);
  if(!Out.IsTriangle(NewID)){Error=TEXT("Native triangle mapping unavailable");return false;}
  Map.Add(ID,NewID);
  // AppendTriangles deliberately renumbers base groups; retain their authored IDs.
  if(Source.HasTriangleGroups())Out.SetTriangleGroup(NewID,Source.GetTriangleGroup(ID));
 }
 // A valid source subset can leave disconnected fans sharing only one vertex.
 // Validate every other invariant before the native repair's checked traversal.
 FDynamicMesh3::FValidityOptions BeforeRepair;
 BeforeRepair.bAllowNonManifoldVertices=true;
 if(!Out.CheckValidity(BeforeRepair,EValidityCheckFailMode::ReturnOnly)){Error=TEXT("Extracted triangle mesh is invalid before point-shared vertex separation");return false;}
 FDynamicMeshEditResult SeparatedVertices;
 Editor.SplitBowties(SeparatedVertices);
 // SplitVertex preserves triangle IDs and duplicates vertex/overlay/weight data.
 if(!Out.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly)){Error=TEXT("Extracted triangle mesh is invalid after point-shared vertex separation");return false;}
 return true;
}
struct FPartitionContext
{
 UWorld* World=nullptr;
 AActor* Owner=nullptr;
 UE::MeshPartition::AMeshPartition* Terrain=nullptr;
 UDynamicMeshComponent* Component=nullptr;
 UE::MeshPartition::UMeshPartitionEditorComponent* Editor=nullptr;
 UE::MeshPartition::UMeshProviderModifier* Source=nullptr;
 NSAIMeshTerrainImport::FSourceSection Snapshot;
};
bool PreparePartition(UE::MeshPartition::UMeshProviderModifier* Source,const FString& Label,FPartitionContext& C,FString& Error)
{
 using namespace UE::MeshPartition;
 UWorld* W=IsInGameThread()&&GEditor&&!GEditor->PlayWorld&&!GIsTransacting?GEditor->GetEditorWorldContext().World():nullptr;
 if(!W||!GEditor->Trans||!W->GetWorldPartition()||!IsValid(Source)||Source->GetClass()!=UMeshProviderModifier::StaticClass()||Source->GetWorld()!=W||!Source->IsRegistered()||!IsValid(Source->GetOwner())||Source->GetOwner()->IsActorBeingDestroyed())
 {Error=TEXT("Split requires a registered native base provider in the current WP editor outside PIE/Undo");return false;}
 AActor* Owner=Source->GetOwner();
 if(!ValidateOwnership(Owner,Source->GetAffectedMeshPartition(),Error))return false;
 AMeshPartition* Terrain=Source->GetAffectedMeshPartition();auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
 if(!IsValid(Terrain)||Terrain->IsActorBeingDestroyed()||Terrain->GetWorld()!=W||Terrain->GetLevel()!=Source->GetOwner()->GetLevel()||!Component||!Component->GetComponentTransform().Equals(Source->GetComponentTransform(),1e-8)||Label.IsEmpty()||Label.Len()>128)
 {Error=TEXT("Split requires same-level initialized terrain, unmodified internal mesh transform and label1..128chars");return false;}
 auto* Editor=Cast<UMeshPartitionEditorComponent>(Terrain->GetMeshPartitionComponent());
 if(!Editor){Error=TEXT("Terrain editor component unavailable");return false;}
 const FName PriorityLayer=Source->GetPriorityLayer();
 if(!Terrain->GetMeshPartitionDefinition()||(!PriorityLayer.IsNone()&&!Terrain->GetMeshPartitionDefinition()->GetModifierTypePriorities().Contains(PriorityLayer)))
 {Error=TEXT("Source priority layer must exist in the terrain definition");return false;}
 if(!FMath::IsFinite(Source->GetPriority())){Error=TEXT("Source priority must be finite");return false;}
 if(!NSAIMeshTerrainConversion::StageComponent(Component,0,false,C.Snapshot,Error))return false;
 C.World=W;C.Owner=Owner;C.Terrain=Terrain;C.Component=Component;C.Editor=Editor;C.Source=Source;
 return true;
}
bool CommitPartition(FPartitionContext& C,const TArray<TArray<int32>>& Bins,const FString& Label,
 const TArray<FIntVector>& Cells,FLuaSessionData& Session,TArray<FString>& OutIds,
 TArray<TMap<int32,int32>>& Maps,FString& Error,bool Resection)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 using namespace NSAIMeshTerrainImport;
 // Every output is extracted into an empty mesh; AppendTriangles cannot safely
 // accumulate into a nonempty overlay mesh in UE5.8.
 TArray<FSourceSection> Staged;int64 Vertices=0;Maps.SetNum(Bins.Num());
 for(int32 I=0;I<Bins.Num();++I)
 {
  auto& Section=Staged.AddDefaulted_GetRef();Section.Materials=C.Snapshot.Materials;Section.WorldTransform=C.Snapshot.WorldTransform;
  if(!ExtractTriangles(C.Snapshot.Mesh,Bins[I],Section.Mesh,Maps[I],Error))return false;
  Vertices+=Section.Mesh.VertexCount();if(Vertices>65536){Error=TEXT("Split duplicates boundary vertices beyond aggregate65536 budget");return false;}
 }
 for(UObject* Object:{static_cast<UObject*>(C.Source),static_cast<UObject*>(C.Owner),static_cast<UObject*>(C.Component),static_cast<UObject*>(C.Terrain),static_cast<UObject*>(C.Owner->GetLevel())})
  if(!Session.EnsureAssetEditable(Object,TEXT("Partition Mesh Terrain source"))){Error=TEXT("Split source/destination package is not editable");return false;}
 FDirtySnapshot Dirty;Dirty.Add(C.Source);Dirty.Add(C.Owner);Dirty.Add(C.Component);Dirty.Add(C.Terrain);Dirty.Add(C.Owner->GetLevel());
 TSet<TWeakObjectPtr<AActor>> BeforeActors;for(AActor* Actor:C.Owner->GetLevel()->Actors)if(IsValid(Actor))BeforeActors.Add(Actor);
 const bool OwnTransaction=!GEditor->IsTransactionActive();FScopedTransaction Transaction(NSLOCTEXT("NeoStack","PartitionTerrainSource","Partition Mesh Terrain Source"));
 FDynamicMesh3 Retained=MoveTemp(Staged[0].Mesh);Staged.RemoveAt(0);
 TArray<FString> NewIds;AMeshPartition* Destination=nullptr;
 if(!CommitSources(C.Terrain,nullptr,MoveTemp(Staged),Label,Session,Destination,NewIds,Error))
 {
  bool Unchanged=true;for(AActor* Actor:C.Owner->GetLevel()->Actors)if(IsValid(Actor)&&!BeforeActors.Contains(Actor)){Unchanged=false;Error+=TEXT("; retained actor: ")+Actor->GetPathName();}
  if(Unchanged){Dirty.Restore();if(OwnTransaction)Transaction.Cancel();}else Error+=TEXT("; split creation compensation incomplete; Undo retained");
  return false;
 }
 OutIds.Add(C.Source->GetPathName());OutIds.Append(NewIds);
 TArray<UMeshProviderModifier*> Created;bool RetainedWritten=false;
 const TArray<FBox> OldBounds=C.Source->ComputeBounds();
 auto Rollback=[&]()
 {
  if(RetainedWritten){C.Source->SetMesh(FDynamicMesh3(C.Snapshot.Mesh),true);C.Source->OnChanged(OldBounds,EChangeType::StateChange);}
  bool RemovedAll=true;TArray<UPackage*> NewPackages;TArray<FString> Survivors;int32 Attempt=0;
  // Iterate all returned identities, not only the subset validated so far.
  for(const FString& ID:NewIds)
  {
   auto* Provider=FindObject<UMeshProviderModifier>(nullptr,*ID);AActor* Actor=IsValid(Provider)?Provider->GetOwner():nullptr;
   if(!IsValid(Actor)){RemovedAll=false;Survivors.Add(ID+TEXT(" [unresolved]"));continue;}
   NewPackages.AddUnique(Actor->GetPackage());bool Removed=false;bool Inject=false;
#if WITH_DEV_AUTOMATION_TESTS
   Inject=(Resection?FailResectionCleanup:FailCleanup)&&Attempt==0;
#endif
   ++Attempt;if(!Inject)Removed=C.World->EditorDestroyActor(Actor,true);
   if(!Removed||IsValid(Actor)){RemovedAll=false;Survivors.Add(ID);}
  }
  C.Editor->OnModifierAssigned();C.Editor->UpdateModifierList();C.Editor->OnBoundsChanged(OldBounds,EChangeType::StateChange);
  FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
  const bool Restored=C.Source->GetMesh()&&C.Source->GetMesh()->IsSameAs(C.Snapshot.Mesh,Same);
  if(RemovedAll&&Restored){for(UPackage* Package:NewPackages)if(!Dirty.Values.Contains(Package))Package->SetDirtyFlag(false);Dirty.Restore();if(OwnTransaction)Transaction.Cancel();OutIds.SetNum(1);}
  else {Error+=TEXT("; split compensation incomplete (source mesh or owned actor), new source: ")+FString::Join(Survivors,TEXT(", "))+TEXT("; Undo retained");}
  return false;
 };
 if(NewIds.Num()!=Bins.Num()-1){Error=TEXT("Created split source unavailable; Undo retained");return Rollback();}
 for(int32 I=0;I<NewIds.Num();++I)
 {
  auto* NewSource=FindObject<UMeshProviderModifier>(nullptr,*NewIds[I]);
  if(!IsValid(NewSource)||!IsValid(NewSource->GetOwner())){Error=TEXT("Created split source unavailable; Undo retained");return Rollback();}
  AActor* NewActor=NewSource->GetOwner();
  if(!ValidateOwnership(NewActor,C.Terrain,Error)){Error=TEXT("New source spawn context: ")+Error;return Rollback();}
  if(NewActor->GetAttachParentActor()!=C.Terrain){Error=TEXT("New base source did not acquire canonical terrain parent");return Rollback();}
  if(!NewActor->CanChangeIsSpatiallyLoadedFlag()){Error=TEXT("New source cannot preserve spatial loading flag");return Rollback();}
  NewActor->Modify();NewActor->SetRuntimeGrid(C.Owner->GetRuntimeGrid());NewActor->SetIsSpatiallyLoaded(C.Owner->GetIsSpatiallyLoaded());
  if(Resection)NewActor->SetActorLabel(FString::Printf(TEXT("%s cell %d %d %d"),*Label,Cells[I+1].X,Cells[I+1].Y,Cells[I+1].Z));
  NewSource->Modify();NewSource->SetIgnoreChanged(true);NewSource->SetPriority(C.Source->GetPriority());NewSource->SetPriorityLayer(C.Source->GetPriorityLayer());NewSource->SetIsDisabledFlag(C.Source->GetIsDisabledFlag());NewSource->SetIgnoreChanged(false);Created.Add(NewSource);
 }
#if WITH_DEV_AUTOMATION_TESTS
 if((Resection?ResectionFailureStage:FailureStage)==1){Error=Resection?TEXT("Injected resection failure after creation"):TEXT("Injected split failure after creation");return Rollback();}
#endif
 C.Owner->Modify();C.Source->Modify();C.Component->Modify();C.Source->SetMesh(MoveTemp(Retained),true);RetainedWritten=true;
#if WITH_DEV_AUTOMATION_TESTS
 if((Resection?ResectionFailureStage:FailureStage)==2){Error=Resection?TEXT("Injected resection failure after retained mesh write"):TEXT("Injected split failure after retained mesh write");return Rollback();}
#endif
 TArray<FBox> Bounds=OldBounds;Bounds.Append(C.Source->ComputeBounds());
 for(auto* NewSource:Created){Bounds.Append(NewSource->ComputeBounds());NewSource->OnChanged(NewSource->ComputeBounds(),EChangeType::StateChange);}
 C.Source->OnChanged(Bounds,EChangeType::StateChange);C.Editor->OnModifierAssigned();C.Editor->UpdateModifierList();C.Editor->OnBoundsChanged(Bounds,EChangeType::StateChange);C.Owner->MarkPackageDirty();return true;
}
}
#if WITH_DEV_AUTOMATION_TESTS
void SetSplitFailureForTest(int32 Stage){FailureStage=Stage;}
void SetSplitCleanupFailureForTest(bool Enabled){FailCleanup=Enabled;}
void SetResectionFailureForTest(int32 Stage){ResectionFailureStage=Stage;}
void SetResectionCleanupFailureForTest(bool Enabled){FailResectionCleanup=Enabled;}
void SetSourceEditFailureForTest(bool Enabled){FailSourceEdit=Enabled;}
#endif
bool EditSourceMesh(UE::MeshPartition::UMeshProviderModifier* Source,const FString& Label,FLuaSessionData& Session,
 TFunctionRef<bool(UE::Geometry::FDynamicMesh3&,const FTransform&,FString&)> Operation,bool& Changed,FString& Error)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 Changed=false;FPartitionContext C;if(!PreparePartition(Source,Label,C,Error))return false;
 FDynamicMesh3 Staged(C.Snapshot.Mesh);
 if(!Operation(Staged,C.Source->GetComponentTransform(),Error))return false;
 if(Staged.VertexCount()>65536||Staged.TriangleCount()>131072||Staged.TriangleCount()==0
  ||!Staged.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly))
 {Error=TEXT("Staged source edit produced invalid or oversized geometry");return false;}
 for(int32 V:Staged.VertexIndicesItr())
 {
  const FVector3d P=Staged.GetVertex(V);
  if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||!FMath::IsFinite(P.Z))
  {Error=TEXT("Staged source edit produced nonfinite vertices");return false;}
 }
 FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
 if(Staged.IsSameAs(C.Snapshot.Mesh,Same))return true;
 if(!Session.EnsureAssetEditable(C.Owner,*Label)||!Session.EnsureAssetEditable(C.Source,*Label)||!Session.EnsureAssetEditable(C.Component,*Label))
 {Error=TEXT("Source edit package is not editable");return false;}
 FDirtySnapshot Dirty;Dirty.Add(C.Owner);Dirty.Add(C.Source);Dirty.Add(C.Component);Dirty.Add(C.Terrain);
 const bool OwnTransaction=!GEditor->IsTransactionActive();
 FScopedTransaction Transaction(FText::FromString(Label));
 C.Owner->Modify();C.Source->Modify();C.Component->Modify();
 const TArray<FBox> OldBounds=C.Source->ComputeBounds();
 C.Source->SetMesh(MoveTemp(Staged),true);
 C.Source->OnChanged(OldBounds,EChangeType::StateChange);
#if WITH_DEV_AUTOMATION_TESTS
 if(FailSourceEdit)
 {
  C.Source->SetMesh(FDynamicMesh3(C.Snapshot.Mesh),true);C.Source->OnChanged(OldBounds,EChangeType::StateChange);
  const bool Restored=C.Source->GetMesh()&&C.Source->GetMesh()->IsSameAs(C.Snapshot.Mesh,Same);
  Error=Restored?TEXT("Injected source edit failure; original mesh restored"):TEXT("Source edit recovery incomplete; Undo retained");
  if(Restored){Dirty.Restore();if(OwnTransaction)Transaction.Cancel();}
  return false;
 }
#endif
 C.Source->MarkPackageDirty();Changed=true;return true;
}
bool SplitSource(UE::MeshPartition::UMeshProviderModifier* Source,const TArray<int32>& TriangleIds,const FString& Label,FLuaSessionData& Session,FSplitResult& Out,FString& Error)
{
 Out=FSplitResult();FPartitionContext C;if(!PreparePartition(Source,Label,C,Error))return false;
 if(TriangleIds.IsEmpty()||TriangleIds.Num()>=C.Snapshot.Mesh.TriangleCount()){Error=TEXT("Select a nonempty proper subset of native zero-based triangle IDs");return false;}
 TSet<int32> Selected;for(int32 ID:TriangleIds)if(!C.Snapshot.Mesh.IsTriangle(ID)||Selected.Contains(ID)){Error=TEXT("Triangle IDs must exist and be unique");return false;}else Selected.Add(ID);
 TArray<TArray<int32>> Bins;Bins.SetNum(2);for(int32 ID:C.Snapshot.Mesh.TriangleIndicesItr())Bins[Selected.Contains(ID)?1:0].Add(ID);
 TArray<FString> IDs;TArray<TMap<int32,int32>> Maps;const bool Result=CommitPartition(C,Bins,Label,{},Session,IDs,Maps,Error,false);
 if(Maps.Num()==2){Out.RetainedTriangleMap=MoveTemp(Maps[0]);Out.NewTriangleMap=MoveTemp(Maps[1]);}
 if(!IDs.IsEmpty())Out.OriginalSourceId=IDs[0];if(IDs.Num()>1)Out.NewSourceId=IDs[1];return Result;
}
bool ResectionSource(UE::MeshPartition::UMeshProviderModifier* Source,FIntVector Cells,FBox WorldBounds,FLuaSessionData& Session,FResectionResult& Out,FString& Error)
{
 Out=FResectionResult();
 int64 Product=1;for(int32 Axis=0;Axis<3;++Axis)
 {
  const double Min=WorldBounds.Min[Axis],Max=WorldBounds.Max[Axis];
  if(Cells[Axis]<1||Cells[Axis]>64||!WorldBounds.IsValid||!FMath::IsFinite(Min)||!FMath::IsFinite(Max)||FMath::Abs(Min)>1e8||FMath::Abs(Max)>1e8||Min>Max||(Min==Max&&Cells[Axis]!=1)){Error=TEXT("Resection requires finite ordered world bounds and cells1..64; flat axes require one cell");return false;}Product*=Cells[Axis];
 }
 if(Product>64){Error=TEXT("Resection grid exceeds64 cells");return false;}
 FPartitionContext C;if(!PreparePartition(Source,TEXT("Resection Terrain"),C,Error))return false;
 for(int32 V:C.Snapshot.Mesh.VertexIndicesItr())
 {
  const FVector P=C.Snapshot.WorldTransform.TransformPosition(FVector(C.Snapshot.Mesh.GetVertex(V)));
  for(int32 Axis=0;Axis<3;++Axis)if(!FMath::IsFinite(P[Axis])||P[Axis]<WorldBounds.Min[Axis]||P[Axis]>WorldBounds.Max[Axis]){Error=TEXT("Resection world bounds must contain every source vertex");return false;}
 }
 TMap<FIntVector,TArray<int32>> Buckets;
 for(int32 T:C.Snapshot.Mesh.TriangleIndicesItr())
 {
  const FVector P=C.Snapshot.WorldTransform.TransformPosition(FVector(C.Snapshot.Mesh.GetTriCentroid(T)));FIntVector Cell(0);
  for(int32 Axis=0;Axis<3;++Axis)
  {
   if(!FMath::IsFinite(P[Axis])){Error=TEXT("Resection centroid is not finite");return false;}
   if(WorldBounds.Max[Axis]>WorldBounds.Min[Axis])
   {
    // Clamp in floating point BEFORE narrowing. Tiny extents and transform
    // rounding must never turn an unbounded ratio into an integer cast.
    const double Fraction=FMath::Clamp((P[Axis]-WorldBounds.Min[Axis])/(WorldBounds.Max[Axis]-WorldBounds.Min[Axis]),0.0,1.0);
    Cell[Axis]=FMath::Min(int32(FMath::FloorToDouble(Fraction*Cells[Axis])),Cells[Axis]-1);
   }
  }
  Buckets.FindOrAdd(Cell).Add(T);
 }
 TArray<FIntVector> Occupied;Buckets.GetKeys(Occupied);Occupied.Sort([](const FIntVector& A,const FIntVector& B){return A.X!=B.X?A.X<B.X:(A.Y!=B.Y?A.Y<B.Y:A.Z<B.Z);});
 if(Occupied.IsEmpty()){Error=TEXT("Resection source has no occupied triangle cells");return false;}
 Out.RetainedSourceId=Source->GetPathName();
 if(Occupied.Num()==1){auto& Entry=Out.Sections.AddDefaulted_GetRef();Entry.Cell=Occupied[0];Entry.SourceId=Out.RetainedSourceId;for(int32 T:C.Snapshot.Mesh.TriangleIndicesItr())Entry.TriangleMap.Add(T,T);return true;}
 TArray<TArray<int32>> Bins;for(const auto& Cell:Occupied)Bins.Add(MoveTemp(Buckets[Cell]));
 TArray<FString> IDs;TArray<TMap<int32,int32>> Maps;
 const bool Result=CommitPartition(C,Bins,TEXT("Resection Terrain"),Occupied,Session,IDs,Maps,Error,true);
 for(int32 I=0;I<IDs.Num();++I){auto& Entry=Out.Sections.AddDefaulted_GetRef();Entry.Cell=Occupied[I];Entry.SourceId=IDs[I];Entry.TriangleMap=MoveTemp(Maps[I]);}
 Out.Changed=Result;return Result;
}
void BindSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 BindResectionSource(Lua,Session,Handle,Path);
 NSAIMeshTerrainWeld::BindWeldSource(Lua,Session,Handle,Path);
 NSAIMeshTerrainHoleFill::BindHoleFillSource(Lua,Session,Handle,Path);
 Handle.set_function("boundary_edges",[&Lua,&Session,Path](sol::object,sol::optional<sol::table> Input)->sol::object
 {
  auto Fail=[&](const FString& E){Session.Log(TEXT("[FAIL] mesh_terrain_source boundary_edges -> ")+E);return sol::make_object(Lua,sol::lua_nil);};
  int32 Offset=0,Limit=128;
  if(Input.has_value())for(auto Pair:Input.value())
  {
   if(!Pair.first.is<std::string>()||!Pair.second.is<double>())return Fail(TEXT("offset and limit must be integers"));
   const std::string Key=Pair.first.as<std::string>();const double Value=Pair.second.as<double>();
   if(!FMath::IsFinite(Value)||Value!=FMath::FloorToDouble(Value))return Fail(TEXT("offset and limit must be finite integers"));
   if(Key=="offset"&&Value>=0&&Value<=393216)Offset=int32(Value);
   else if(Key=="limit"&&Value>=1&&Value<=512)Limit=int32(Value);
   else return Fail(TEXT("Expected offset0..393216 and limit1..512 only"));
  }
  auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UMeshProviderModifier>(nullptr,*Path):nullptr;
  if(!IsValid(Source)||Source->GetClass()!=UMeshProviderModifier::StaticClass()||!Source->IsRegistered()
   ||!GEditor||Source->GetWorld()!=GEditor->GetEditorWorldContext().World()||GEditor->PlayWorld)
   return Fail(TEXT("Expected exact loaded native base source in current editor world outside PIE"));
  const FDynamicMesh3* Mesh=Source->GetMesh();
  if(!Mesh||Mesh->VertexCount()>65536||Mesh->TriangleCount()>131072
   ||Mesh->MaxVertexID()>65536||Mesh->MaxTriangleID()>131072||Mesh->MaxEdgeID()>393216)
   return Fail(TEXT("Source mesh exceeds inspection geometry/index limits"));
  if(Mesh->HasAttributes())
  {
   const auto* A=Mesh->Attributes();
   if(A->NumUVLayers()>8||A->NumNormalLayers()>3||A->NumWeightLayers()>128||A->NumPolygroupLayers()>128)
    return Fail(TEXT("Source attributes exceed inspection limits"));
   for(int32 I=0;I<A->NumUVLayers();++I)if(A->GetUVLayer(I)->MaxElementID()>393216)return Fail(TEXT("Source UV indices exceed inspection limits"));
   for(int32 I=0;I<A->NumNormalLayers();++I)if(A->GetNormalLayer(I)->MaxElementID()>393216)return Fail(TEXT("Source normal indices exceed inspection limits"));
   if(A->HasPrimaryColors()&&A->PrimaryColors()->MaxElementID()>393216)return Fail(TEXT("Source color indices exceed inspection limits"));
  }
  if(!Mesh->CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly))
   return Fail(TEXT("Source mesh is invalid or exceeds inspection limits"));
  TArray<int32> IDs;for(int32 E:Mesh->EdgeIndicesItr())if(Mesh->IsBoundaryEdge(E))IDs.Add(E);IDs.Sort();
  sol::table Out=Lua.create_table(),Items=Lua.create_table();int32 Index=1;
  const FTransform Transform=Source->GetComponentTransform();
  for(int32 I=Offset;I<FMath::Min(IDs.Num(),Offset+Limit);++I)
  {
   const int32 E=IDs[I];const FIndex2i V=Mesh->GetOrientedBoundaryEdgeV(E);
   sol::table Row=Lua.create_table(),Vertices=Lua.create_table(),Positions=Lua.create_table();
   for(int32 J=0;J<2;++J)
   {
    const FVector P=Transform.TransformPosition(FVector(Mesh->GetVertex(V[J])));
    if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||!FMath::IsFinite(P.Z))return Fail(TEXT("Boundary contains nonfinite world positions"));
    sol::table Position=Lua.create_table();Position["x"]=P.X;Position["y"]=P.Y;Position["z"]=P.Z;
    Vertices[J+1]=V[J];Positions[J+1]=Position;
   }
   Row["edge_id"]=E;Row["vertex_ids"]=Vertices;Row["positions"]=Positions;Row["triangle_id"]=Mesh->GetEdgeT(E).A;Items[Index++]=Row;
  }
  Out["items"]=Items;Out["total"]=IDs.Num();Out["offset"]=Offset;Out["limit"]=Limit;
  Out["has_more"]=Offset+Limit<IDs.Num();Out["source_id"]=TCHAR_TO_UTF8(*Path);
  return sol::make_object(Lua,Out);
 });
 Handle.set_function("split",[&Lua,&Session,Path](sol::object,sol::table Options)->sol::object
 {
  auto Fail=[&](const FString& E){Session.Log(TEXT("[FAIL] mesh_terrain_source split -> ")+E);return sol::make_object(Lua,sol::lua_nil);};
  for(auto Pair:Options)if(!Pair.first.is<std::string>()||(Pair.first.as<std::string>()!="triangle_ids"&&Pair.first.as<std::string>()!="label"))return Fail(TEXT("Unknown split option"));
  sol::object IDObject=Options["triangle_ids"],LabelObject=Options["label"];
  if(!IDObject.is<sol::table>()||(LabelObject.valid()&&LabelObject!=sol::lua_nil&&!LabelObject.is<std::string>()))return Fail(TEXT("triangle_ids must be a dense array and label a string"));
  sol::table Table=IDObject.as<sol::table>();TMap<int32,int32> Ordered;int32 Count=0;
  for(auto Pair:Table)
  {
   if(++Count>131072||!Pair.first.is<double>()||!Pair.second.is<double>())return Fail(TEXT("Triangle selection exceeds limit or is not numeric"));
   const double Index=Pair.first.as<double>(),Value=Pair.second.as<double>();
   if(!FMath::IsFinite(Index)||Index<1||Index>131072||Index!=FMath::FloorToDouble(Index)||!FMath::IsFinite(Value)||Value<0||Value>131071||Value!=FMath::FloorToDouble(Value))return Fail(TEXT("Selection requires integer array indices and native triangle IDs0..131071"));
   Ordered.Add(int32(Index),int32(Value));
  }
  TArray<int32> IDs;for(int32 I=1;I<=Count;++I){const int32* Value=Ordered.Find(I);if(!Value)return Fail(TEXT("Triangle selection must be dense"));IDs.Add(*Value);}
  auto* Source=Path.StartsWith(TEXT("/"))?FindObject<UMeshProviderModifier>(nullptr,*Path):nullptr;
  if(!Source||Source->GetPathName()!=Path)return Fail(TEXT("Expected exact loaded base provider path"));
  FSplitResult Result;FString Error;
  if(!SplitSource(Source,IDs,UTF8_TO_TCHAR(Options.get_or("label",std::string("Split Terrain Source")).c_str()),Session,Result,Error))return Fail(Error);
  auto MapTable=[&](const TMap<int32,int32>& Map){sol::table T=Lua.create_table();TArray<int32> Keys;Map.GetKeys(Keys);Keys.Sort();int32 I=1;for(int32 Key:Keys){sol::table Entry=Lua.create_table();Entry["old_id"]=Key;Entry["new_id"]=Map[Key];T[I++]=Entry;}return T;};
  sol::table R=Lua.create_table();R["original_source_id"]=TCHAR_TO_UTF8(*Result.OriginalSourceId);R["new_source_id"]=TCHAR_TO_UTF8(*Result.NewSourceId);R["retained_triangle_map"]=MapTable(Result.RetainedTriangleMap);R["new_triangle_map"]=MapTable(Result.NewTriangleMap);R["saved"]=false;return sol::make_object(Lua,R);
 });
}
}
#endif
