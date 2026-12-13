#include "MeshTerrainMergeBinding.h"
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshTerrainConversionBinding.h"
#include "MeshTerrainImportBinding.h"
#include "Lua/NeoLuaState.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/BillboardComponent.h"
#include "DynamicMeshEditor.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Level.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainMerge
{
namespace
{
#if WITH_DEV_AUTOMATION_TESTS
int32 FailureStage=0;
bool FailRecovery=false;
#endif
struct FInput
{
 UE::MeshPartition::UMeshProviderModifier* Source=nullptr;
 AActor* Actor=nullptr;
 UDynamicMeshComponent* Component=nullptr;
 NSAIMeshTerrainImport::FSourceSection Snapshot;
 FString Path,ActorPath,Label;
 FGuid Guid;
 UPackage* Package=nullptr;
 FName Grid,Layer;
 double Priority=0;
 bool Spatial=false,Disabled=false;
};
bool Ownership(AActor* Actor,UE::MeshPartition::AMeshPartition* Terrain,FString& Error)
{
 using namespace UE::MeshPartition;
 if(Actor->GetClass()!=AActor::StaticClass()||Actor->GetAttachParentActor()!=Terrain){Error=TEXT("Merge requires plain source actors with canonical terrain parent");return false;}
 TArray<AActor*> Children;Actor->GetAttachedActors(Children);
 if(!Children.IsEmpty()){Error=TEXT("Merge source actors cannot own attached child actors");return false;}
 auto* Provider=Cast<UMeshProviderModifier>(Actor->GetRootComponent());
 auto* Mesh=Provider?Cast<UDynamicMeshComponent>(Provider->GetDefaultSubobjectByName(TEXT("MeshComponent"))):nullptr;
 if(!Provider||Provider->GetClass()!=UMeshProviderModifier::StaticClass()||!Mesh||Mesh->GetClass()!=UDynamicMeshComponent::StaticClass()){Error=TEXT("Merge requires the exact native provider root and internal dynamic mesh component");return false;}
 for(UActorComponent* Component:Actor->GetComponents())
 {
  if(Component==Provider||Component==Mesh)continue;
  // USceneComponent::CreateSpriteComponent creates this transient editor-only
  // visualization on the actor, not as a named provider default subobject.
  const auto* Billboard=Cast<UBillboardComponent>(Component);
  if(Billboard&&Billboard->GetClass()==UBillboardComponent::StaticClass()
   &&Billboard->HasAllFlags(RF_Transient|RF_TextExportTransient)
   &&Billboard->IsVisualizationComponent()&&Billboard->GetAttachParent()==Provider)continue;
  Error=TEXT("Merge source has an unsupported additional actor component: ")+(Component?Component->GetPathName():TEXT("<null>"));return false;
 }
 auto* Property=FindFProperty<FArrayProperty>(AActor::StaticClass(),AActor::GetDataLayerAssetsPropertyName());
 if(!Property){Error=TEXT("Actor DataLayerAssets schema unavailable");return false;}
 FScriptArrayHelper Layers(Property,Property->ContainerPtrToValuePtr<void>(Actor));
 if(Layers.Num()||Actor->HasDataLayers()||Actor->HasContentBundle()||Actor->GetExternalDataLayerAsset()){Error=TEXT("Merge does not support source data-layer/content-bundle membership");return false;}
 return true;
}
bool SameLayout(const UE::Geometry::FDynamicMesh3& A,const UE::Geometry::FDynamicMesh3& B)
{
 if(A.HasVertexNormals()!=B.HasVertexNormals()||A.HasVertexColors()!=B.HasVertexColors()||A.HasVertexUVs()!=B.HasVertexUVs()||A.HasTriangleGroups()!=B.HasTriangleGroups()||A.HasAttributes()!=B.HasAttributes())return false;
 if(!A.HasAttributes())return true;
 return A.Attributes()->NumUVLayers()==B.Attributes()->NumUVLayers()&&A.Attributes()->NumNormalLayers()==B.Attributes()->NumNormalLayers()&&A.Attributes()->HasPrimaryColors()==B.Attributes()->HasPrimaryColors();
}
bool AddNames(const UE::Geometry::FDynamicMesh3& Mesh,TArray<FName>& Weights,TArray<FName>& Groups,FString& Error)
{
 if(!Mesh.HasAttributes())return true;
 for(bool Weight:{true,false})
 {
  TSet<FName> Seen;const int32 Count=Weight?Mesh.Attributes()->NumWeightLayers():Mesh.Attributes()->NumPolygroupLayers();
  for(int32 I=0;I<Count;++I)
  {
   const FName Name=Weight?Mesh.Attributes()->GetWeightLayer(I)->GetName():Mesh.Attributes()->GetPolygroupLayer(I)->GetName();
   if(Name.IsNone()||Seen.Contains(Name)){Error=TEXT("Merge requires unique nonempty weight/polygroup channel names per source");return false;}
   Seen.Add(Name);(Weight?Weights:Groups).AddUnique(Name);
  }
 }
 if(Weights.Num()>128||Groups.Num()>128){Error=TEXT("Merged named channel count exceeds128");return false;}
 return true;
}
}
#if WITH_DEV_AUTOMATION_TESTS
void SetMergeFailureForTest(int32 Stage){FailureStage=Stage;}
void SetMergeRecoveryFailureForTest(bool Enabled){FailRecovery=Enabled;}
#endif
bool MergeSources(UE::MeshPartition::UMeshProviderModifier* Retained,const TArray<UE::MeshPartition::UMeshProviderModifier*>& Others,FLuaSessionData& Session,FMergeResult& Out,FString& Error,const FExecutionScope& ExecutionScope)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 Out=FMergeResult();
 UWorld* W=IsInGameThread()&&GEditor&&!GEditor->PlayWorld&&!GIsTransacting?GEditor->GetEditorWorldContext().World():nullptr;
 if(!W||!W->GetWorldPartition()||!GEditor->Trans||(GEditor->IsTransactionActive()&&!ExecutionScope)){Error=TEXT("Merge requires current WP editor outside PIE/Undo and owns its root transaction; nested transactions are refused");return false;}
 if(Others.Num()<1||Others.Num()>15||!IsValid(Retained)){Error=TEXT("Merge requires retained source and1..15 other sources");return false;}
 AMeshPartition* Terrain=Retained->GetAffectedMeshPartition();
 if(!IsValid(Terrain)||Terrain->IsActorBeingDestroyed()||Terrain->GetWorld()!=W){Error=TEXT("Merge terrain unavailable");return false;}
 auto* Editor=Cast<UMeshPartitionEditorComponent>(Terrain->GetMeshPartitionComponent());
 if(!Editor){Error=TEXT("Merge terrain editor component unavailable");return false;}
 if(!Terrain->GetMeshPartitionDefinition()||(!Retained->GetPriorityLayer().IsNone()&&!Terrain->GetMeshPartitionDefinition()->GetModifierTypePriorities().Contains(Retained->GetPriorityLayer()))){Error=TEXT("Merge priority layer must be declared in the terrain definition");return false;}
 TArray<UMeshProviderModifier*> Sources{Retained};Sources.Append(Others);TSet<UMeshProviderModifier*> Seen;
 TArray<FInput> Inputs;TArray<FName> Weights,Groups;TArray<int64> OverlayCounts;int64 Vertices=0,Triangles=0;
 TMap<UPackage*,bool> Dirty;
 auto RecordDirty=[&](UObject* Object){for(UPackage* P:{Object->GetPackage(),Object->GetOutermost()})if(P&&!Dirty.Contains(P))Dirty.Add(P,P->IsDirty());};
 for(auto* Source:Sources)
 {
  if(!IsValid(Source)||Source->GetClass()!=UMeshProviderModifier::StaticClass()||Seen.Contains(Source)||!Source->IsRegistered()||Source->GetWorld()!=W||Source->GetAffectedMeshPartition()!=Terrain||!IsValid(Source->GetOwner())||Source->GetOwner()->IsActorBeingDestroyed()||Source->GetOwner()->GetLevel()!=Terrain->GetLevel())
  {Error=TEXT("Merge needs distinct loaded native base providers in the same terrain and level");return false;}
  Seen.Add(Source);AActor* Actor=Source->GetOwner();
  if(!Ownership(Actor,Terrain,Error))return false;
  auto* Component=Cast<UDynamicMeshComponent>(Source->GetDefaultSubobjectByName(TEXT("MeshComponent")));
  if(!Component||!Component->GetComponentTransform().Equals(Source->GetComponentTransform(),1e-8)){Error=TEXT("Merge internal source transform unavailable or changed");return false;}
  if(!FMath::IsFinite(Source->GetPriority())||Source->GetPriority()!=Retained->GetPriority()||Source->GetPriorityLayer()!=Retained->GetPriorityLayer()||Source->GetIsDisabledFlag()!=Retained->GetIsDisabledFlag()||Actor->GetRuntimeGrid()!=Retained->GetOwner()->GetRuntimeGrid()||Actor->GetIsSpatiallyLoaded()!=Retained->GetOwner()->GetIsSpatiallyLoaded())
  {Error=TEXT("Merge sources must match finite priority, priority layer, disabled flag, runtime grid and spatial loading");return false;}
  FInput& Input=Inputs.AddDefaulted_GetRef();Input.Source=Source;Input.Actor=Actor;Input.Component=Component;
  if(!NSAIMeshTerrainConversion::StageComponent(Component,0,false,Input.Snapshot,Error))return false;
  Vertices+=Input.Snapshot.Mesh.VertexCount();Triangles+=Input.Snapshot.Mesh.TriangleCount();
  if(Vertices>65536||Triangles>131072){Error=TEXT("Merged geometry exceeds65536 vertices/131072 triangles");return false;}
  if(!SameLayout(Inputs[0].Snapshot.Mesh,Input.Snapshot.Mesh)){Error=TEXT("Merge requires matching indexed UV/normal/color and legacy vertex channel layouts");return false;}
  if(Input.Snapshot.Mesh.HasAttributes()&&Input.Snapshot.Mesh.Attributes()->NumNormalLayers()==2){Error=TEXT("Merge requires0/1 normal layers or complete three-layer tangent space");return false;}
  // AppendMesh preserves even unused overlay elements. Bound each accumulated
  // layer before copying rather than assuming triangle count bounds its storage.
  if(Input.Snapshot.Mesh.HasAttributes())
  {
   const auto* A=Input.Snapshot.Mesh.Attributes();const int32 Count=A->NumUVLayers()+A->NumNormalLayers()+(A->HasPrimaryColors()?1:0);
   if(OverlayCounts.IsEmpty())OverlayCounts.Init(0,Count);
   int32 Slot=0;
   for(int32 I=0;I<A->NumUVLayers();++I)OverlayCounts[Slot++]+=A->GetUVLayer(I)->ElementCount();
   for(int32 I=0;I<A->NumNormalLayers();++I)OverlayCounts[Slot++]+=A->GetNormalLayer(I)->ElementCount();
   if(A->HasPrimaryColors())OverlayCounts[Slot++]+=A->PrimaryColors()->ElementCount();
   for(int64 CountInLayer:OverlayCounts)if(CountInLayer>393216){Error=TEXT("Merged overlay exceeds393216 elements per layer");return false;}
  }
  if(!AddNames(Input.Snapshot.Mesh,Weights,Groups,Error))return false;
  Input.Path=Source->GetPathName();Input.ActorPath=Actor->GetPathName();Input.Label=Actor->GetActorLabel();Input.Guid=Actor->GetActorGuid();Input.Package=Actor->GetPackage();Input.Grid=Actor->GetRuntimeGrid();Input.Spatial=Actor->GetIsSpatiallyLoaded();Input.Priority=Source->GetPriority();Input.Layer=Source->GetPriorityLayer();Input.Disabled=Source->GetIsDisabledFlag();
  for(UObject* Object:{static_cast<UObject*>(Source),static_cast<UObject*>(Actor),static_cast<UObject*>(Component)}){if(!Session.EnsureAssetEditable(Object,TEXT("Merge Mesh Terrain sources"))){Error=TEXT("Merge input package is not editable");return false;}RecordDirty(Object);}
 }
 for(UObject* Object:{static_cast<UObject*>(Terrain),static_cast<UObject*>(Terrain->GetLevel())}){if(!Session.EnsureAssetEditable(Object,TEXT("Merge Mesh Terrain sources"))){Error=TEXT("Merge destination package is not editable");return false;}RecordDirty(Object);}
 FDynamicMesh3 Merged;Merged.EnableMatchingAttributes(Inputs[0].Snapshot.Mesh);
 if(!Merged.HasAttributes())Merged.EnableAttributes();
 auto* Attr=Merged.Attributes();Attr->EnableMaterialID();Attr->SetNumWeightLayers(Weights.Num());Attr->SetNumPolygroupLayers(Groups.Num());
 for(int32 I=0;I<Weights.Num();++I)Attr->GetWeightLayer(I)->SetName(Weights[I]);
 for(int32 I=0;I<Groups.Num();++I)Attr->GetPolygroupLayer(I)->SetName(Groups[I]);
 TArray<UMaterialInterface*> Materials=Inputs[0].Snapshot.Materials;FDynamicMeshEditor MeshEditor(&Merged);
 for(int32 InputIndex=0;InputIndex<Inputs.Num();++InputIndex)
 {
  const FInput& Input=Inputs[InputIndex];FDynamicMesh3 Local=Input.Snapshot.Mesh;
  TArray<int32> Slots;
  for(int32 I=0;I<Input.Snapshot.Materials.Num();++I)
  {
   auto* Material=Input.Snapshot.Materials[I];int32 Slot=InputIndex==0?I:Materials.IndexOfByKey(Material);
   if(Slot==INDEX_NONE)Slot=Materials.Add(Material);Slots.Add(Slot);
  }
  if(Materials.Num()>64){Error=TEXT("Merged material table exceeds64 slots");return false;}
  if(InputIndex>0)MeshTransforms::ApplyTransform(Local,FTransform3d(Input.Snapshot.WorldTransform*Inputs[0].Snapshot.WorldTransform.Inverse()),true);
  for(int32 V:Local.VertexIndicesItr())for(int32 Axis=0;Axis<3;++Axis)if(!FMath::IsFinite(Local.GetVertex(V)[Axis])||FMath::Abs(Local.GetVertex(V)[Axis])>1e8){Error=TEXT("Merged local coordinates exceed finite bounds");return false;}
  TArray<int32> IDs;for(int32 T:Local.TriangleIndicesItr())IDs.Add(T);
  // UE5.8 AppendTriangles reinitializes ALL destination overlay triangles;
  // it is safe for split's empty outputs but not repeated accumulation.
  FMeshIndexMappings Mapping;MeshEditor.AppendMesh(&Local,Mapping);
  auto& TriangleMap=Out.TriangleMaps.Add(Input.Path);
  for(int32 T:IDs)
  {
   const int32 NewT=Mapping.GetNewTriangle(T);if(!Merged.IsTriangle(NewT)){Error=TEXT("Native merge triangle map unavailable");return false;}
   TriangleMap.Add(T,NewT);if(Local.HasTriangleGroups())Merged.SetTriangleGroup(NewT,Local.GetTriangleGroup(T));
   Attr->GetMaterialID()->SetValue(NewT,Slots[Local.HasAttributes()&&Local.Attributes()->HasMaterialID()?Local.Attributes()->GetMaterialID()->GetValue(T):0]);
   for(int32 G=0;G<Groups.Num();++G)Attr->GetPolygroupLayer(G)->SetValue(NewT,0);
   if(Local.HasAttributes())for(int32 G=0;G<Local.Attributes()->NumPolygroupLayers();++G){auto* Layer=Local.Attributes()->GetPolygroupLayer(G);Attr->GetPolygroupLayer(Groups.IndexOfByKey(Layer->GetName()))->SetValue(NewT,Layer->GetValue(T));}
  }
  for(const auto& Pair:Mapping.GetVertexMap().GetForwardMap())
  {
   const float Zero=0;for(int32 I=0;I<Weights.Num();++I)Attr->GetWeightLayer(I)->SetValue(Pair.Value,&Zero);
   if(Local.HasAttributes())for(int32 I=0;I<Local.Attributes()->NumWeightLayers();++I){auto* Layer=Local.Attributes()->GetWeightLayer(I);float Value=0;Layer->GetValue(Pair.Key,&Value);Attr->GetWeightLayer(Weights.IndexOfByKey(Layer->GetName()))->SetValue(Pair.Value,&Value);}
  }
 }
 if(!Merged.CheckValidity(FDynamicMesh3::FValidityOptions(),EValidityCheckFailMode::ReturnOnly)){Error=TEXT("Staged merged mesh failed native validity");return false;}
 auto Mutate=[&]()->bool
 {
 if(GEditor->IsTransactionActive()){Error=TEXT("Merge mutation requires its own root transaction");return false;}
 Out.RetainedSourceId=Inputs[0].Path;for(int32 I=1;I<Inputs.Num();++I)Out.ConsumedSourceIds.Add(Inputs[I].Path);
 TArray<FBox> Bounds;for(const FInput& Input:Inputs)Bounds.Append(Input.Source->ComputeBounds());
 TUniquePtr<FScopedTransaction> Transaction=MakeUnique<FScopedTransaction>(NSLOCTEXT("NeoStack","MergeTerrainSources","Merge Mesh Terrain Sources"));
 const FGuid OwnedTransactionId=GUndo?GUndo->GetContext().TransactionId:FGuid();
 auto Recover=[&]()
 {
  Transaction.Reset();bool Recovered=false;
  if(!OwnedTransactionId.IsValid()||GEditor->Trans->GetUndoContext(false).TransactionId!=OwnedTransactionId){Error+=TEXT("; merge recovery refused because the current Undo entry is not this operation; history preserved");return false;}
#if WITH_DEV_AUTOMATION_TESTS
  if(!FailRecovery)
#endif
  Recovered=GEditor->UndoTransaction(true);
  FDynamicMesh3::FSameAsOptions Same;Same.bCheckEdgeIDs=true;Same.bCheckNormals=true;Same.bCheckColors=true;Same.bCheckUVs=true;Same.bCheckGroups=true;Same.bCheckAttributes=true;Same.EpsilonFloat=0;Same.EpsilonDouble=0;
  for(const FInput& Input:Inputs)
  {
   auto* Actual=FindObject<UMeshProviderModifier>(nullptr,*Input.Path);
   if(!Recovered||!IsValid(Actual)||Actual!=Input.Source||!Actual->IsRegistered()||Actual->GetAffectedMeshPartition()!=Terrain||!IsValid(Input.Component)||Actual->GetDefaultSubobjectByName(TEXT("MeshComponent"))!=Input.Component||Actual->GetOwner()!=Input.Actor||!IsValid(Input.Actor)||Input.Actor->GetPathName()!=Input.ActorPath||Input.Actor->GetActorGuid()!=Input.Guid||Input.Actor->GetPackage()!=Input.Package||Input.Actor->GetAttachParentActor()!=Terrain||Input.Actor->GetActorLabel()!=Input.Label||Input.Actor->GetRuntimeGrid()!=Input.Grid||Input.Actor->GetIsSpatiallyLoaded()!=Input.Spatial||Actual->GetPriority()!=Input.Priority||Actual->GetPriorityLayer()!=Input.Layer||Actual->GetIsDisabledFlag()!=Input.Disabled||!Actual->GetComponentTransform().Equals(Input.Snapshot.WorldTransform,1e-8)||!Actual->GetMesh()||!Actual->GetMesh()->IsSameAs(Input.Snapshot.Mesh,Same)){Recovered=false;break;}
   if(Input.Component->GetNumMaterials()!=Input.Snapshot.Materials.Num()){Recovered=false;break;}
   for(int32 I=0;I<Input.Snapshot.Materials.Num();++I)if(Input.Component->GetMaterial(I)!=Input.Snapshot.Materials[I])Recovered=false;
  }
  if(Recovered){for(const auto& Pair:Dirty)Pair.Key->SetDirtyFlag(Pair.Value);Error+=TEXT("; original source identities and data restored by Undo; failed-operation Redo remains available");}
  else
  {
   Error+=TEXT("; merge recovery incomplete; Undo/Redo history preserved; current sources:");
   for(const FInput& Input:Inputs){auto* Current=FindObject<UMeshProviderModifier>(nullptr,*Input.Path);Error+=TEXT(" ")+Input.Path+(IsValid(Current)?TEXT(" [present]"):TEXT(" [missing]"));}
  }
  return false;
 };
 Inputs[0].Actor->Modify();Retained->Modify();Inputs[0].Component->Modify();
 Retained->SetMesh(MoveTemp(Merged),true);for(int32 I=0;I<Materials.Num();++I)Retained->SetMaterial(I,Materials[I]);
 Retained->OnChanged(Bounds,EChangeType::StateChange);
#if WITH_DEV_AUTOMATION_TESTS
 if(FailureStage==1){Error=TEXT("Injected merge failure after retained write");return Recover();}
#endif
 for(int32 I=1;I<Inputs.Num();++I)
 {
  Inputs[I].Actor->Modify();Inputs[I].Source->Modify();Inputs[I].Component->Modify();
  if(!W->EditorDestroyActor(Inputs[I].Actor,true)){Error=TEXT("Could not delete consumed merge source: ")+Inputs[I].Path;return Recover();}
#if WITH_DEV_AUTOMATION_TESTS
  if(FailureStage==I+1){Error=TEXT("Injected merge failure after deletion ")+FString::FromInt(I);return Recover();}
#endif
 }
 Bounds.Append(Retained->ComputeBounds());Retained->OnChanged(Bounds,EChangeType::StateChange);Editor->OnModifierAssigned();Editor->UpdateModifierList();Editor->OnBoundsChanged(Bounds,EChangeType::StateChange);
 Inputs[0].Actor->MarkPackageDirty();return true;
 };
 return ExecutionScope?ExecutionScope(Mutate,Error):Mutate();
}
void BindSource(sol::state& Lua,FLuaSessionData& Session,sol::table& Handle,const FString& Path)
{
 using namespace UE::MeshPartition;
 Handle.set_function("merge",[&Lua,&Session,Path](sol::object,sol::table Options)->sol::object
 {
  auto Fail=[&](const FString& E){Session.Log(TEXT("[FAIL] mesh_terrain_source merge -> ")+E);return sol::make_object(Lua,sol::lua_nil);};
  for(auto Pair:Options)if(!Pair.first.is<std::string>()||Pair.first.as<std::string>()!="source_ids")return Fail(TEXT("Unknown merge option"));
  sol::object Value=Options["source_ids"];if(!Value.is<sol::table>())return Fail(TEXT("source_ids must be a dense array of exact provider paths"));
  TMap<int32,FString> Ordered;int32 Count=0;for(auto Pair:Value.as<sol::table>())
  {
   if(++Count>15||!Pair.first.is<double>()||!Pair.second.is<std::string>())return Fail(TEXT("source_ids requires1..15 exact string paths"));
   double Index=Pair.first.as<double>();if(!FMath::IsFinite(Index)||Index<1||Index>15||Index!=FMath::FloorToDouble(Index))return Fail(TEXT("source_ids indices must be1..15 integers"));
   Ordered.Add(int32(Index),UTF8_TO_TCHAR(Pair.second.as<std::string>().c_str()));
  }
  auto Resolve=[](const FString& ID){auto* Source=ID.StartsWith(TEXT("/"))?FindObject<UMeshProviderModifier>(nullptr,*ID):nullptr;return Source&&Source->GetPathName()==ID?Source:nullptr;};
  TArray<UMeshProviderModifier*> Others;for(int32 I=1;I<=Count;++I){const FString* ID=Ordered.Find(I);if(!ID||!Resolve(*ID))return Fail(TEXT("source_ids must be dense exact loaded provider paths"));Others.Add(Resolve(*ID));}
  FExecutionScope Scope;
  if(TSharedPtr<FNeoLuaState> Runner=FNeoLuaState::FindForState(Lua.lua_state()))
   Scope=[Runner](TFunctionRef<bool()> Operation,FString& ScopeError){return Runner->RunIsolatedTransaction(TEXT("Mesh Terrain destructive merge"),Operation,ScopeError);};
  FMergeResult Result;FString Error;if(!MergeSources(Resolve(Path),Others,Session,Result,Error,Scope))return Fail(Error);
  sol::table R=Lua.create_table(),Consumed=Lua.create_table(),Maps=Lua.create_table();R["retained_source_id"]=TCHAR_TO_UTF8(*Result.RetainedSourceId);int32 N=1;for(const FString& ID:Result.ConsumedSourceIds)Consumed[N++]=TCHAR_TO_UTF8(*ID);
  TArray<FString> InputIDs{Result.RetainedSourceId};InputIDs.Append(Result.ConsumedSourceIds);N=1;
  for(const FString& ID:InputIDs){sol::table Entry=Lua.create_table(),Triangles=Lua.create_table();Entry["source_id"]=TCHAR_TO_UTF8(*ID);const auto& Map=Result.TriangleMaps[ID];TArray<int32> Keys;Map.GetKeys(Keys);Keys.Sort();int32 I=1;for(int32 Key:Keys){sol::table T=Lua.create_table();T["old_id"]=Key;T["new_id"]=Map[Key];Triangles[I++]=T;}Entry["triangles"]=Triangles;Maps[N++]=Entry;}
  R["consumed_source_ids"]=Consumed;R["triangle_maps"]=Maps;R["saved"]=false;return sol::make_object(Lua,R);
 });
}
}
#endif
