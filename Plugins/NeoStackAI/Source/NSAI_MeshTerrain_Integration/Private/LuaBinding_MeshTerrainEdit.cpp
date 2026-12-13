// Copyright 2025-2026 Betide Studio. All Rights Reserved.
#include "MeshTerrainEditBinding.h"
#include "MeshTerrainTopologyBinding.h"
#include "MeshTerrainMergeBinding.h"
#ifndef WITH_NSAI_MESHTERRAIN_INTEGRATION
#define WITH_NSAI_MESHTERRAIN_INTEGRATION 0
#endif
#if WITH_NSAI_MESHTERRAIN_INTEGRATION
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierActor.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionMeshData.h"
#include "Modifiers/MeshPartitionMeshProvider.h"
#include "Modifiers/MeshPartitionProjectSculptLayersModifier.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshSculptLayers.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Sculpting/MeshInflateBrushOps.h"
#include "Sculpting/MeshMoveBrushOps.h"
#include "Sculpting/MeshPinchBrushOps.h"
#include "Sculpting/KelvinletBrushOp.h"
#include "Sculpting/MeshSmoothingBrushOps.h"
#include "Sculpting/MeshPlaneBrushOps.h"
#include "Sculpting/MeshEraseSculptLayerBrushOps.h"
#include "Editor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/Level.h"
#include "Misc/App.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIMeshTerrainEdit
{
namespace
{
constexpr int32 MaxVertices=65536;
constexpr int32 MaxTriangles=131072;
UWorld* EditorWorld() { return GEditor && !GEditor->PlayWorld && IsInGameThread() ? GEditor->GetEditorWorldContext().World() : nullptr; }
std::string Text(const FString& S) { return TCHAR_TO_UTF8(*S); }
sol::object Fail(sol::state& L,FLuaSessionData& S,const FString& Error) { S.Log(TEXT("[FAIL] mesh_terrain_source -> ")+Error); return sol::make_object(L,sol::lua_nil); }
UE::MeshPartition::UModifierComponent* Resolve(const FString& Path)
{
 using namespace UE::MeshPartition;
 auto* C=FindObject<UModifierComponent>(nullptr,*Path);
 return EditorWorld() && IsValid(C) && C->GetWorld()==EditorWorld() && IsValid(C->GetOwner()) && !C->GetOwner()->IsActorBeingDestroyed() &&
  (C->IsA<UMeshProviderModifier>() || C->IsA<UProjectMeshLayersModifier>()) ? C : nullptr;
}
bool Keys(const sol::table& O,const TSet<FString>& Allowed,FString& Error)
{
 for (const auto& P : O)
 {
  if (!P.first.is<std::string>() || !Allowed.Contains(UTF8_TO_TCHAR(P.first.as<std::string>().c_str()))) { Error=TEXT("Unknown option or non-string option key"); return false; }
 }
 return true;
}
bool Number(const sol::table& O,const char* Key,double Default,double Min,double Max,double& Out,FString& Error)
{
 sol::object V=O[Key]; Out=Default;
 if (V.valid() && V!=sol::lua_nil) { if (!V.is<double>()) { Error=TEXT("Expected numeric option: ")+FString(UTF8_TO_TCHAR(Key)); return false; } Out=V.as<double>(); }
 if (!FMath::IsFinite(Out)||Out<Min||Out>Max) { Error=TEXT("Numeric option outside supported range: ")+FString(UTF8_TO_TCHAR(Key)); return false; }
 return true;
}
bool Vector(const sol::table& O,const char* Key,const FVector& Default,FVector& Out,FString& Error)
{
 sol::object V=O[Key]; Out=Default;
 if (!V.valid() || V==sol::lua_nil) return true;
 if (!V.is<sol::table>()) { Error=TEXT("Expected x/y/z table"); return false; }
 sol::table T=V.as<sol::table>();
 return Keys(T,{TEXT("x"),TEXT("y"),TEXT("z")},Error) && Number(T,"x",Default.X,-1e8,1e8,Out.X,Error) && Number(T,"y",Default.Y,-1e8,1e8,Out.Y,Error) && Number(T,"z",Default.Z,-1e8,1e8,Out.Z,Error);
}
sol::table Vec(sol::state& L,const FVector3d& V) { sol::table R=L.create_table(); R["x"]=V.X; R["y"]=V.Y; R["z"]=V.Z; return R; }
float WeightAt(const UE::Geometry::FDynamicMeshWeightAttribute* Attribute,int32 Vertex) { float Value=0; Attribute->GetValue(Vertex,&Value); return Value; }
bool CanEvaluateSculpt(FString& Error)
{
 using namespace UE::MeshPartition;
 // Native FBuildTask::Wait (also called by GetMesh) queues a game-thread
 // continuation. Core refuses to pump named tasks from inside another task.
 // NeoLua runs on the editor ticker; reject other callers before any mutation.
 if (FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread))
 {
  Error=TEXT("Sculpt evaluation cannot run inside a game-thread task; execute through the NeoLua editor-ticker dispatcher");
  return false;
 }
 return true;
}
bool Extract(UE::MeshPartition::UModifierComponent* C,UE::Geometry::FDynamicMesh3& Mesh,FString& Error)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 if (!C) { Error=TEXT("Source handle is stale or unavailable outside the editor world"); return false; }
 if (auto* Base=Cast<UMeshProviderModifier>(C))
 {
  const FDynamicMesh3* Source=Base->GetMesh();
  if (!Source || Source->VertexCount()>MaxVertices || Source->TriangleCount()>MaxTriangles) { Error=TEXT("Base mesh unavailable or exceeds 65536 vertices/131072 triangles"); return false; }
  Mesh=*Source;
 }
 else
 {
  if (!CanEvaluateSculpt(Error)) return false;
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(C); auto* Editor=C->GetMeshPartitionEditorComponent();
  if (!Sculpt || !Editor || !FApp::CanEverRender()) { Error=TEXT("Sculpt extraction requires initialized terrain and a rendering editor"); return false; }
  Editor->UpdateModifierList();
  const auto OrientedBounds=Sculpt->GetBoundsForEdit();
  TArray<FBox> Bounds; for (const FOrientedBox3d& B : OrientedBounds) Bounds.Add(FBox(B));
  // Preview GroupRegistry lags synchronous create/edit/undo. CurrentModifiers
  // supplies newly created sources; completed groups preserve any wider group
  // dependencies. Use the same native priority filter for budget and execution.
  TArray<UModifierComponent*> Affected; Editor->GetModifiersWithinBounds(Affected,Bounds);
  TArray<UModifierComponent*> GroupMembers; Editor->GetModifiersAffectingBounds(GroupMembers,Bounds);
  for (auto* M : GroupMembers) Affected.AddUnique(M);
  const auto* Definition=Editor->GetMegaMeshDefinition();
  if (!Definition) {Error=TEXT("Terrain definition is unavailable");return false;}
  FBuilderSettings Settings;
  Settings.TypePriorities=Definition->GetModifierTypePriorities();
  Settings.ModifierFilter=FilterHelpers::FilterModifiersByLastModifierToBuild(FModifierDesc(*Sculpt),false);
  Affected.RemoveAll([&](UModifierComponent* M){return !IsValid(M)||!M->IsRegistered()||M->GetAffectedMeshPartition()!=Sculpt->GetAffectedMeshPartition()||M->IsDisabled()||!Settings.ModifierFilter(Settings,FModifierDesc(*M));});
  if (Affected.Num()>128) { Error=TEXT("Edit bounds touch more than 128 upstream modifiers; reduce sculpt extents"); return false; }
  double Complexity=0,Multiplier=1; bool HasBase=false;
  for (const UModifierComponent* M : Affected)
  {
   Complexity+=FMath::Max(0.0,M->GetComplexity()); Multiplier*=FMath::Max(1.0,static_cast<double>(M->GetComplexityMultiplier()));
   HasBase|=M->IsBase() && !M->IsDisabled();
  }
  if (!HasBase) {Error=TEXT("Edit bounds contain no enabled loaded base section; move the sculpt bounds onto source terrain");return false;}
  if (!FMath::IsFinite(Complexity*Multiplier)||Complexity*Multiplier>MaxVertices) { Error=TEXT("Estimated evaluated mesh exceeds edit complexity limit; reduce extents or base density"); return false; }
  Settings.ModifiersToProcess=MoveTemp(Affected);
  Settings.Transform=Editor->GetOwner()->GetTransform();
  Settings.FilterBounds=OrientedBounds;
  Settings.MaxSectionComplexity=TNumericLimits<double>::Max();
  Settings.bCacheResult=true;
  Settings.TexcoordGenerationOptions=FChannelCollectionUVLayoutOptions::GetFromDefinition(Definition);
  auto Tasks=Build::LaunchBuilds(Settings);
  Build::Wait(Tasks);
  if (Tasks.Num()!=1 || !Tasks[0].GetTask()) {Error=TEXT("Native source extraction produced no single edit region; no source changed");return false;}
  auto Built=Tasks[0].GetTask()->GetMesh();
  if (!Built) {Error=TEXT("Native source extraction returned no mesh; no source changed");return false;}
  Built->ConvertToDynamicMesh(Mesh);
  const FTransformSRT3d TerrainTransform(Editor->GetOwner()->GetTransform()), ModifierTransform(C->GetComponentTransform());
  MeshTransforms::ApplyTransform(Mesh,
   [&](const FVector3d& P){return ModifierTransform.InverseTransformPosition(TerrainTransform.TransformPosition(P));},
   [&](const FVector3f& N){return FVector3f(ModifierTransform.InverseTransformNormal(TerrainTransform.TransformNormal(FVector3d(N))));});
  FMergeCoincidentMeshEdges Merger(&Mesh); Merger.bWeldAttrsOnMergedEdges=false;
  if (!Merger.Apply()) {Error=TEXT("Native edit seam welding failed; source unchanged");return false;}
  Sculpt->PrepareForEdit(Mesh);
 }
 if (Mesh.VertexCount()==0 || Mesh.TriangleCount()==0 || Mesh.VertexCount()>MaxVertices || Mesh.TriangleCount()>MaxTriangles)
 { Error=TEXT("Evaluated edit mesh is empty or exceeds 65536 vertices/131072 triangles"); return false; }
 return true;
}
bool Commit(UE::MeshPartition::UModifierComponent* C,UE::Geometry::FDynamicMesh3&& Mesh,FLuaSessionData& S,FString& Error)
{
 using namespace UE::MeshPartition;
 if (!S.EnsureAssetEditable(C,TEXT("Mesh Terrain source edit"))) { Error=TEXT("Source package is not editable"); return false; }
 FScopedTransaction Tx(NSLOCTEXT("NeoStack","MeshTerrainSourceEdit","Edit Mesh Terrain source"));
 C->GetOwner()->Modify(); C->Modify();
 if (auto* Base=Cast<UMeshProviderModifier>(C)) Base->SetMesh(MoveTemp(Mesh),true);
 else if (auto* Sculpt=Cast<UProjectMeshLayersModifier>(C)) Sculpt->ApplyEditWithMesh(Mesh);
 else { Tx.Cancel(); Error=TEXT("Unsupported source class"); return false; }
 C->MarkPackageDirty(); return true;
}
sol::table Info(sol::state& L,UE::MeshPartition::UModifierComponent* C)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 sol::table R=L.create_table(); R["id"]=Text(C->GetPathName()); R["actor_path"]=Text(C->GetOwner()->GetPathName());
 R["kind"]=C->IsA<UMeshProviderModifier>() ? "base_section" : "sculpt_modifier";
 if (auto* Base=Cast<UMeshProviderModifier>(C))
 {
  const auto* Mesh=Base->GetMesh(); R["vertex_count"]=Mesh ? Mesh->VertexCount() : 0; R["triangle_count"]=Mesh ? Mesh->TriangleCount() : 0;
  // World-space AABB of the authored mesh (the terrain actor itself has no primitives, so callers
  // size PCG hosts/placement areas from this). Transform the local box corners by the component.
  if (Mesh && Mesh->VertexCount()>0)
  {
   const UE::Geometry::FAxisAlignedBox3d Local=Mesh->GetBounds(); const FTransform& Xf=C->GetComponentTransform(); FBox World(EForceInit::ForceInit);
   for (int Corner=0; Corner<8; ++Corner) World+=Xf.TransformPosition(FVector((Corner&1)?Local.Max.X:Local.Min.X,(Corner&2)?Local.Max.Y:Local.Min.Y,(Corner&4)?Local.Max.Z:Local.Min.Z));
   auto V=[&L](const FVector& P){ sol::table T=L.create_table(); T["x"]=P.X; T["y"]=P.Y; T["z"]=P.Z; return T; };
   sol::table B=L.create_table(); B["min"]=V(World.Min); B["max"]=V(World.Max); B["center"]=V(World.GetCenter()); B["extent"]=V(World.GetExtent()); B["valid"]=true; R["bounds"]=B;
  }
 }
 if (auto* Sculpt=Cast<UProjectMeshLayersModifier>(C))
 {
  R["layer_count"]=Sculpt->LayerWeights.Num(); R["active_layer"]=Sculpt->GetActiveLayer(); sol::table Channels=L.create_table(); int I=0;
  for (const auto& E : Sculpt->GetChannelEntries()) { sol::table Row=L.create_table(); Row["name"]=Text(E.ChannelName.GetName().ToString()); Row["method"]=E.Method==ESculptLayerSetWeightChannelMethod::Add ? "add" : "set"; Channels[++I]=Row; }
  R["channels"]=Channels;
 }
 return R;
}
struct FStampOptions
{
 FVector Center; double Radius=250,Strength=.5,Falloff=.5,DeltaTime=.03; double Layer=1;
};
bool ReadStamp(const sol::table& O,FStampOptions& Stamp,FString& Error)
{
 if (!Vector(O,"center",FVector::ZeroVector,Stamp.Center,Error) || !Number(O,"radius",250,.01,100000,Stamp.Radius,Error) ||
     !Number(O,"strength",.5,0,1,Stamp.Strength,Error)||!Number(O,"falloff",.5,0,1,Stamp.Falloff,Error)||
     !Number(O,"delta_time",.03,.001,1,Stamp.DeltaTime,Error)||!Number(O,"layer",1,1,32,Stamp.Layer,Error)) return false;
 if (Stamp.Layer!=FMath::FloorToDouble(Stamp.Layer)) { Error=TEXT("layer must be an integer, one-based editable layer index"); return false; }
 return true;
}
double Falloff(const FVector3d& P,const FVector3d& Center,double Radius,double FalloffAmount)
{
 const double D=(P-Center).Length()/Radius;
 if (D>=1) return 0;
 const double Inner=1-FalloffAmount;
 if (D<=Inner) return 1;
 const double T=(D-Inner)/FMath::Max(FalloffAmount,UE_DOUBLE_SMALL_NUMBER);
 return 1-T*T*(3-2*T);
}
bool LocalStamp(UE::MeshPartition::UModifierComponent* C,const FStampOptions& O,FVector3d& Center,double& Radius,FString& Error)
{
 const FVector Scale=C->GetComponentScale();
 if (Scale.GetMin()<=UE_DOUBLE_SMALL_NUMBER || !FMath::IsNearlyEqual(Scale.X,Scale.Y,1e-6)||!FMath::IsNearlyEqual(Scale.X,Scale.Z,1e-6)) { Error=TEXT("Stamp operations require a positive uniform component scale"); return false; }
 Center=C->GetComponentTransform().InverseTransformPosition(O.Center); Radius=O.Radius/Scale.X; return true;
}
// Reconstruct layer attributes through their owning attribute set. UE 5.8's
// DiscardSculptLayer/MergeSculptLayers remove owned attributes without removing
// their registered-attribute pointers; copying that result can dereference freed
// memory. DiscardSculptLayers unregisters the complete collection correctly.
bool EditLayers(UE::MeshPartition::UProjectMeshLayersModifier* Sculpt,const FString& Action,const sol::table& O,FLuaSessionData& S,FString& Error)
{
 using namespace UE::Geometry;
 const int32 Count=Sculpt->LayerWeights.Num();
 for(double SourceWeight:Sculpt->LayerWeights)
  if(!FMath::IsFinite(SourceWeight)) {Error=TEXT("Non-finite source layer weight; source unchanged");return false;}
 double First=1,Last=1,Weight=1; FString Name;
 if(Action==TEXT("add"))
 {
  if(!Keys(O,{TEXT("name"),TEXT("weight")},Error)||!Number(O,"weight",1,-100,100,Weight,Error)) return false;
  sol::object Value=O["name"];
  if(Value.valid()&&Value!=sol::lua_nil&&!Value.is<std::string>()) {Error=TEXT("Layer name must be a string");return false;}
  Name=UTF8_TO_TCHAR(O.get_or("name",std::string("SculptLayer")).c_str());
  if(Name.IsEmpty()||Name.Len()>128||Count>=32) {Error=TEXT("Layer name must be 1..128 characters; at most 32 editable layers");return false;}
 }
 else
 {
  const bool Merge=Action==TEXT("merge"),Move=Action==TEXT("move");
  if(!Keys(O,Merge?TSet<FString>{TEXT("first"),TEXT("last")}:Move?TSet<FString>{TEXT("index"),TEXT("to")}:TSet<FString>{TEXT("index")},Error)||
     !Number(O,Merge?"first":"index",1,1,Count,First,Error)||First!=FMath::FloorToDouble(First)) {if(Error.IsEmpty())Error=TEXT("Expected one-based integer layer index");return false;}
  if(Merge||Move)
  {
   if(!Number(O,Merge?"last":"to",First,1,Count,Last,Error)||Last!=FMath::FloorToDouble(Last)) {if(Error.IsEmpty())Error=TEXT("Expected one-based integer layer index");return false;}
   if(Move&&First==Last)return true;
   if(Merge&&(First>=Last||Sculpt->LayerWeights[static_cast<int32>(First)-1]==0)) {Error=TEXT("Merge requires first < last and nonzero first-layer weight; base layer is protected");return false;}
  }
  else if(Count<=1) {Error=TEXT("Keep at least one editable layer; remove the modifier to discard its entire contribution");return false;}
 }
 FDynamicMesh3 Mesh; if(!Extract(Sculpt,Mesh,Error))return false;
 auto* Original=Mesh.HasAttributes()?Mesh.Attributes()->GetSculptLayers():nullptr;
 if(!Original||Original->NumLayers()!=Count+1) {Error=TEXT("Evaluated layer index mismatch");return false;}
 // The snapshot keeps source attributes alive until every value is copied.
 FDynamicMesh3 Snapshot(Mesh);const auto* Source=Snapshot.Attributes()->GetSculptLayers();
 for(double SourceWeight:Source->GetLayerWeights())
  if(!FMath::IsFinite(SourceWeight)) {Error=TEXT("Non-finite source layer weight; source unchanged");return false;}
 if(Action==TEXT("merge")&&Source->GetLayerWeights()[static_cast<int32>(First)]==0)
  {Error=TEXT("Cannot merge into a zero-weight layer; source unchanged");return false;}
 TArray<int32> Order;for(int32 I=0;I<=Count;++I)Order.Add(I);
 if(Action==TEXT("add"))Order.Add(INDEX_NONE);
 else if(Action==TEXT("remove"))Order.RemoveAt(static_cast<int32>(First));
 else if(Action==TEXT("move")) {const int32 I=static_cast<int32>(First);Order.RemoveAt(I);Order.Insert(I,static_cast<int32>(Last));}
 else Order.RemoveAt(static_cast<int32>(First)+1,static_cast<int32>(Last-First));
 Mesh.Attributes()->DiscardSculptLayers();Mesh.Attributes()->EnableSculptLayers(Order.Num());
 auto* Layers=Mesh.Attributes()->GetSculptLayers();TArray<double> Weights;Weights.Reserve(Order.Num());
 for(int32 Out=0;Out<Order.Num();++Out)
 {
  const int32 In=Order[Out];auto* Layer=Layers->GetLayer(Out);
  Layer->SetName(In==INDEX_NONE?FName(*Name):Source->GetLayer(In)->GetName());
  Weights.Add(In==INDEX_NONE?Weight:Source->GetLayerWeights()[In]);
  for(int32 VID:Mesh.VertexIndicesItr())
  {
   FVector3d Offset=FVector3d::Zero();if(In!=INDEX_NONE)Source->GetLayer(In)->GetValue(VID,Offset);
   if(Action==TEXT("merge")&&In==static_cast<int32>(First))
    for(int32 J=In+1;J<=static_cast<int32>(Last);++J) {FVector3d Other;Source->GetLayer(J)->GetValue(VID,Other);Offset+=Other*(Source->GetLayerWeights()[J]/Source->GetLayerWeights()[In]);}
   if(!FMath::IsFinite(Offset.X)||!FMath::IsFinite(Offset.Y)||!FMath::IsFinite(Offset.Z)) {Error=TEXT("Layer composition overflow; source unchanged");return false;}
   Layer->SetValue(VID,Offset);
  }
 }
 // Rebuild first uses unit weights. Validate that intermediate as well as the
 // requested weighted sum before engine SetVertex/normals see either value.
 for(int32 VID:Mesh.VertexIndicesItr())
 {
  FVector3d UnitSum=FVector3d::Zero(),WeightedSum=FVector3d::Zero();
  for(int32 I=0;I<Order.Num();++I)
  {
   FVector3d Offset;Layers->GetLayer(I)->GetValue(VID,Offset);
   UnitSum+=Offset;WeightedSum+=Offset*Weights[I];
   if(!FMath::IsFinite(UnitSum.X)||!FMath::IsFinite(UnitSum.Y)||!FMath::IsFinite(UnitSum.Z)||
      !FMath::IsFinite(WeightedSum.X)||!FMath::IsFinite(WeightedSum.Y)||!FMath::IsFinite(WeightedSum.Z))
    {Error=TEXT("Layer vertex composition overflow; source unchanged");return false;}
  }
 }
 int32 Active=Source->GetActiveLayer();
 if(Action==TEXT("merge")&&Active>=static_cast<int32>(First)&&Active<=static_cast<int32>(Last))Active=static_cast<int32>(First);
 const int32 MappedActive=Order.Find(Active);
 Active=MappedActive!=INDEX_NONE?MappedActive:FMath::Clamp(Active,1,Order.Num()-1);
 if(Action==TEXT("add"))Active=Order.Num()-1;
 Layers->RebuildMesh();Layers->UpdateLayerWeights(Weights);Layers->SetActiveLayer(Active);
 for(int32 VID:Mesh.VertexIndicesItr())
 {
  const FVector3d Position=Mesh.GetVertex(VID);
  if(!FMath::IsFinite(Position.X)||!FMath::IsFinite(Position.Y)||!FMath::IsFinite(Position.Z))
   {Error=TEXT("Layer vertex composition overflow; source unchanged");return false;}
 }
 FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
 return Commit(Sculpt,MoveTemp(Mesh),S,Error);
}
sol::table Handle(sol::state& L,FLuaSessionData& S,UE::MeshPartition::UModifierComponent* C)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 const FString Path=C->GetPathName(); sol::table H=L.create_table(); H["id"]=Text(Path);
 NSAIMeshTerrainTopology::BindSource(L,S,H,Path);
 NSAIMeshTerrainMerge::BindSource(L,S,H,Path);
 H.set_function("info",[&L,&S,Path](sol::object)->sol::object { auto* Source=Resolve(Path); return Source ? sol::make_object(L,Info(L,Source)) : Fail(L,S,TEXT("Stale source handle")); });
 H.set_function("list_layers",[&L,&S,Path](sol::object)->sol::object {
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path)); if (!Sculpt) return Fail(L,S,TEXT("Expected sculpt modifier"));
  sol::table Rows=L.create_table();
  for (int I=0;I<Sculpt->LayerWeights.Num();++I) { sol::table R=L.create_table(); R["index"]=I+1; R["name"]=Text(Sculpt->GetLayerName(I).ToString()); R["weight"]=Sculpt->LayerWeights[I]; Rows[I+1]=R; }
 return sol::make_object(L,Rows);
 });
 for(const auto& Entry:TArray<TPair<std::string,FString>>{{"add_layer",TEXT("add")},{"remove_layer",TEXT("remove")},{"move_layer",TEXT("move")},{"merge_layers",TEXT("merge")}})
 {
  const FString Action=Entry.Value;
  H.set_function(Entry.Key,[&L,&S,Path,Action](sol::object,sol::table O)->sol::object {
   auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path));if(!Sculpt)return Fail(L,S,TEXT("Expected sculpt modifier"));
   FString Error;return EditLayers(Sculpt,Action,O,S,Error)?sol::make_object(L,true):Fail(L,S,Error);
  });
 }
 // Standalone active-layer selection: the engine stores the selected editable layer on the
 // modifier (ActiveLayer, one-based over editable layers) and reads it back from the edited
 // mesh's sculpt layers, so route through the same extract/commit path for Undo/Redo.
 H.set_function("set_active_layer",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path)); if (!Sculpt) return Fail(L,S,TEXT("Expected sculpt modifier"));
  FString Error; double Index=1;
  if (!Keys(O,{TEXT("index")},Error)||!Number(O,"index",1,1,Sculpt->LayerWeights.Num(),Index,Error)||Index!=FMath::FloorToDouble(Index)) return Fail(L,S,Error.IsEmpty()?TEXT("Expected one-based integer layer index"):Error);
  if (Sculpt->GetActiveLayer()==static_cast<int32>(Index)) return sol::make_object(L,true);
  FDynamicMesh3 Mesh; if (!Extract(Sculpt,Mesh,Error)) return Fail(L,S,Error);
  auto* Layers=Mesh.HasAttributes()?Mesh.Attributes()->GetSculptLayers():nullptr;
  if (!Layers||Index>=Layers->NumLayers()) return Fail(L,S,TEXT("Evaluated layer index mismatch"));
  Layers->SetActiveLayer(static_cast<int32>(Index));
  return Commit(Sculpt,MoveTemp(Mesh),S,Error)?sol::make_object(L,true):Fail(L,S,Error);
 });
 // Whole-layer clear: zero every offset of one editable layer (the base layer 0 is protected),
 // keep its name/weight, rebuild vertex positions and normals, and commit transactionally.
 H.set_function("clear_layer",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path)); if (!Sculpt) return Fail(L,S,TEXT("Expected sculpt modifier"));
  FString Error; double Index=Sculpt->GetActiveLayer();
  if (!Keys(O,{TEXT("index")},Error)||!Number(O,"index",Sculpt->GetActiveLayer(),1,Sculpt->LayerWeights.Num(),Index,Error)||Index!=FMath::FloorToDouble(Index)) return Fail(L,S,Error.IsEmpty()?TEXT("Expected one-based integer layer index; the base layer is protected"):Error);
  for (double W:Sculpt->LayerWeights) if (!FMath::IsFinite(W)) return Fail(L,S,TEXT("Non-finite source layer weight; source unchanged"));
  FDynamicMesh3 Mesh; if (!Extract(Sculpt,Mesh,Error)) return Fail(L,S,Error);
  auto* Layers=Mesh.HasAttributes()?Mesh.Attributes()->GetSculptLayers():nullptr;
  if (!Layers||Index>=Layers->NumLayers()) return Fail(L,S,TEXT("Evaluated layer index mismatch"));
  auto* Layer=Layers->GetLayer(static_cast<int32>(Index));
  bool bAnyOffset=false;
  for (int32 VID:Mesh.VertexIndicesItr()) { FVector3d Offset; Layer->GetValue(VID,Offset); if (Offset!=FVector3d::Zero()) { bAnyOffset=true; break; } }
  if (!bAnyOffset) return sol::make_object(L,true);
  for (int32 VID:Mesh.VertexIndicesItr()) Layer->SetValue(VID,FVector3d::Zero());
  Layers->RebuildMesh();
  for (int32 VID:Mesh.VertexIndicesItr())
  {
   const FVector3d Position=Mesh.GetVertex(VID);
   if (!FMath::IsFinite(Position.X)||!FMath::IsFinite(Position.Y)||!FMath::IsFinite(Position.Z)) return Fail(L,S,TEXT("Layer vertex composition overflow; source unchanged"));
  }
  FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
  return Commit(Sculpt,MoveTemp(Mesh),S,Error)?sol::make_object(L,true):Fail(L,S,Error);
 });
 H.set_function("configure_layer",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path)); if (!Sculpt) return Fail(L,S,TEXT("Expected sculpt modifier"));
  FString Error; double Index=1,Weight=1;
  if (!Keys(O,{TEXT("index"),TEXT("name"),TEXT("weight")},Error)||!Number(O,"index",1,1,Sculpt->LayerWeights.Num(),Index,Error)||Index!=FMath::FloorToDouble(Index)) return Fail(L,S,Error.IsEmpty()?TEXT("Invalid layer index"):Error);
  if (!Number(O,"weight",Sculpt->LayerWeights[static_cast<int>(Index)-1],-100,100,Weight,Error)) return Fail(L,S,Error);
  const FString Name=UTF8_TO_TCHAR(O.get_or("name",Text(Sculpt->GetLayerName(static_cast<int>(Index)-1).ToString())).c_str());
  if (Name.IsEmpty()||Name.Len()>128) return Fail(L,S,TEXT("Layer name must be 1..128 characters"));
  if (Sculpt->LayerWeights[static_cast<int>(Index)-1]==Weight && Sculpt->GetLayerName(static_cast<int>(Index)-1)==FName(*Name)) return sol::make_object(L,true);
  FDynamicMesh3 Mesh; if (!Extract(Sculpt,Mesh,Error)) return Fail(L,S,Error);
  auto* Layers=Mesh.Attributes()->GetSculptLayers();
  if (!Layers||Index>=Layers->NumLayers()) return Fail(L,S,TEXT("Evaluated layer index mismatch"));
  Layers->GetLayer(static_cast<int>(Index))->SetName(FName(*Name));
  TArray<double> Weights(Layers->GetLayerWeights()); Weights[static_cast<int>(Index)]=Weight; Layers->UpdateLayerWeights(Weights);
  return Commit(Sculpt,MoveTemp(Mesh),S,Error)?sol::make_object(L,true):Fail(L,S,Error);
 });
 H.set_function("sculpt",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  UModifierComponent* Source=Resolve(Path); if (!Source) return Fail(L,S,TEXT("Stale source handle"));
  FString Error; FStampOptions Options;
  if (!Keys(O,{TEXT("brush"),TEXT("center"),TEXT("radius"),TEXT("strength"),TEXT("falloff"),TEXT("delta_time"),TEXT("layer"),TEXT("direction"),TEXT("plane_origin"),TEXT("plane_normal"),TEXT("side"),TEXT("end_center"),TEXT("normal"),TEXT("depth"),TEXT("kelvin_strength")},Error)||!ReadStamp(O,Options,Error)) return Fail(L,S,Error);
  const std::string Brush=O.get_or("brush",std::string("inflate"));
  const bool bPlane=Brush=="plane"||Brush=="flatten";
  const bool bMove=Brush=="move",bPinch=Brush=="pinch",bPull=Brush=="kelvin_pull"||Brush=="kelvin_sharp_pull",bScale=Brush=="kelvin_scale",bTwist=Brush=="kelvin_twist";
  const bool bDrag=bMove||bPull,bKelvinStrength=bScale||bTwist;
  if (Brush!="inflate"&&Brush!="smooth"&&Brush!="erase_layer"&&!bPlane&&!bDrag&&!bPinch&&!bKelvinStrength) return Fail(L,S,TEXT("Unsupported native sculpt brush"));
  auto Has=[&](const char* Key){sol::object V=O[Key];return V.valid()&&V!=sol::lua_nil;};
  if((bDrag||bKelvinStrength)&&(Has("strength")||Has("delta_time")))return Fail(L,S,TEXT("This brush does not use strength/delta_time; drag uses end_center, Kelvin scale/twist use kelvin_strength"));
  if(bDrag&&Has("direction"))return Fail(L,S,TEXT("Drag direction is defined by end_center"));
  FVector EndCenter=Options.Center,BrushNormal=FVector::UpVector;double Depth=0,KelvinStrength=.5;
  if(bDrag){if(!Has("end_center")||!sol::object(O["end_center"]).is<sol::table>()||!Vector(O,"end_center",Options.Center,EndCenter,Error))return Fail(L,S,TEXT("Drag requires finite end_center x/y/z"));if((EndCenter-Options.Center).Size()>Options.Radius*4)return Fail(L,S,TEXT("Drag displacement is bounded to four brush radii"));}
  else if(Has("end_center"))return Fail(L,S,TEXT("end_center requires move or Kelvin pull"));
  if(bPinch||bTwist){if(!Has("normal")||!sol::object(O["normal"]).is<sol::table>()||!Vector(O,"normal",FVector::ZeroVector,BrushNormal,Error)||!BrushNormal.Normalize())return Fail(L,S,TEXT("pinch/twist require a finite nonzero world normal"));}
  else if(Has("normal"))return Fail(L,S,TEXT("normal requires pinch or Kelvin twist"));
  if(bPinch){if(!Number(O,"depth",0,-1,1,Depth,Error))return Fail(L,S,Error);}
  else if(Has("depth"))return Fail(L,S,TEXT("depth requires pinch"));
  if(bKelvinStrength){if(!Number(O,"kelvin_strength",.5,0,10,KelvinStrength,Error))return Fail(L,S,Error);}
  else if(Has("kelvin_strength"))return Fail(L,S,TEXT("kelvin_strength requires Kelvin scale/twist"));
  if(Brush=="erase_layer")
  {
   auto* Sculpt=Cast<UProjectMeshLayersModifier>(Source);
   if(!Sculpt)return Fail(L,S,TEXT("erase_layer requires a projected sculpt source; base layers are protected"));
   for(double W:Sculpt->LayerWeights)if(!FMath::IsFinite(W))return Fail(L,S,TEXT("erase_layer requires finite source layer weights"));
   sol::object D=O["direction"];if(D.valid()&&D!=sol::lua_nil)return Fail(L,S,TEXT("erase_layer moves toward other layers and does not accept direction"));
  }
  FVector PlaneOrigin=FVector::ZeroVector,PlaneNormal=FVector::UpVector;
  EPlaneBrushSideMode Side=EPlaneBrushSideMode::BothSides;
  if(bPlane)
  {
   sol::object OriginOption=O["plane_origin"],NormalOption=O["plane_normal"];
   if(!OriginOption.is<sol::table>()||!NormalOption.is<sol::table>())return Fail(L,S,TEXT("plane and flatten require explicit plane_origin and plane_normal x/y/z tables"));
   sol::object DirectionOption=O["direction"];if(DirectionOption.valid()&&DirectionOption!=sol::lua_nil)return Fail(L,S,TEXT("Plane brushes use side rather than direction"));
   if(!Vector(O,"plane_origin",FVector::ZeroVector,PlaneOrigin,Error)||!Vector(O,"plane_normal",FVector::ZeroVector,PlaneNormal,Error))return Fail(L,S,Error);
   if(!PlaneNormal.Normalize())return Fail(L,S,TEXT("plane_normal must be nonzero"));
   sol::object SideOption=O["side"];if(SideOption.valid()&&SideOption!=sol::lua_nil&&!SideOption.is<std::string>())return Fail(L,S,TEXT("side must be both, push_down, or pull_towards"));
   const std::string Mode=O.get_or("side",std::string("both"));
   if(Mode=="push_down")Side=EPlaneBrushSideMode::PushDown;else if(Mode=="pull_towards")Side=EPlaneBrushSideMode::PullTowards;else if(Mode!="both")return Fail(L,S,TEXT("side must be both, push_down, or pull_towards"));
  }
  else for(const char* Key:{"plane_origin","plane_normal","side"}) {sol::object V=O[Key];if(V.valid()&&V!=sol::lua_nil)return Fail(L,S,TEXT("Plane options require brush plane or flatten"));}
  double Direction=1; if (!Number(O,"direction",1,-1,1,Direction,Error)||(Direction!=1&&Direction!=-1)) return Fail(L,S,TEXT("direction must be 1 or -1"));
  FVector3d Center; double Radius; if (!LocalStamp(Source,Options,Center,Radius,Error)) return Fail(L,S,Error);
  FDynamicMesh3 Mesh; if (!Extract(Source,Mesh,Error)) return Fail(L,S,Error);
  if (Source->IsA<UProjectMeshLayersModifier>())
  {
   auto* Layers=Mesh.Attributes()->GetSculptLayers();
   if (!Layers||Options.Layer>=Layers->NumLayers()||Layers->GetLayerWeights()[static_cast<int>(Options.Layer)]==0||Layers->SetActiveLayer(static_cast<int>(Options.Layer))!=Options.Layer) return Fail(L,S,TEXT("Sculpt layer must exist and have nonzero weight"));
  }
  TArray<int32> Vertices;
  // Move is a drag from the initial ROI; native Kelvin pulls update their ROI
  // at the current stamp. This API executes one bounded start/end stamp.
  const FVector3d ROICenter=bPull?Source->GetComponentTransform().InverseTransformPosition(EndCenter):Center;
  for (int VID : Mesh.VertexIndicesItr()) if ((Mesh.GetVertex(VID)-ROICenter).SquaredLength()<Radius*Radius && (!Source->IsA<UMeshProviderModifier>() || !Mesh.IsBoundaryVertex(VID))) Vertices.Add(VID);
  if (Vertices.IsEmpty()||(!bDrag&&!bKelvinStrength&&Options.Strength==0)||(bDrag&&EndCenter==Options.Center)||(bKelvinStrength&&KelvinStrength==0)) { sol::table R=L.create_table(); R["changed_vertices"]=0; return sol::make_object(L,R); }
  TUniquePtr<FMeshSculptBrushOp> Op;
  TStrongObjectPtr<UMeshSculptBrushOpProps> Props;
  if (Brush=="inflate") { Op=MakeUnique<FInflateBrushOp>(); Props.Reset(NewObject<UInflateBrushOpProps>()); }
  else if(bMove){Op=MakeUnique<FMoveBrushOp>();Props.Reset(NewObject<UMoveBrushOpProps>());}
  else if(bPinch){Op=MakeUnique<FPinchBrushOp>();Props.Reset(NewObject<UPinchBrushOpProps>());}
  else if(Brush=="kelvin_pull"){Op=MakeUnique<FPullKelvinletBrushOp>();Props.Reset(NewObject<UPullKelvinletBrushOpProps>());}
  else if(Brush=="kelvin_sharp_pull"){Op=MakeUnique<FSharpPullKelvinletBrushOp>();Props.Reset(NewObject<USharpPullKelvinletBrushOpProps>());}
  else if(bScale){Op=MakeUnique<FScaleKelvinletBrushOp>();auto* P=NewObject<UScaleKelvinletBrushOpProps>();P->Strength=KelvinStrength;Props.Reset(P);}
  else if(bTwist){Op=MakeUnique<FTwistKelvinletBrushOp>();auto* P=NewObject<UTwistKelvinletBrushOpProps>();P->Strength=KelvinStrength;Props.Reset(P);}
  else if(Brush=="smooth") { Op=MakeUnique<FSmoothBrushOp>(); auto* Smooth=NewObject<USmoothBrushOpProps>(); Smooth->Iterations=1; Props.Reset(Smooth); }
  else if(Brush=="erase_layer") {Op=MakeUnique<FEraseSculptLayerBrushOp>();Props.Reset(NewObject<UEraseSculptLayerBrushOpProps>());}
  else if(Brush=="plane") {Op=MakeUnique<FPlaneBrushOp>();auto* Plane=NewObject<UFixedPlaneBrushOpProps>();Plane->WhichSide=Side;Props.Reset(Plane);}
  else {Op=MakeUnique<FFlattenBrushOp>();auto* Plane=NewObject<UFlattenBrushOpProps>();Plane->WhichSide=Side;Props.Reset(Plane);}
  Op->PropertySet=Props.Get(); Op->Falloff=MakeShared<FMeshSculptFallofFunc>();
  Op->Falloff->FalloffFunc=[](const FSculptBrushStamp& Stamp,const FVector3d& P){return Falloff(P,Stamp.LocalFrame.Origin,Stamp.Radius,Stamp.Falloff);};
  FSculptBrushStamp Stamp; Stamp.LocalFrame=FFrame3d(Center); Stamp.WorldFrame=FFrame3d(Options.Center); Stamp.PrevLocalFrame=Stamp.LocalFrame; Stamp.PrevWorldFrame=Stamp.WorldFrame;
  Stamp.Radius=Radius; Stamp.Power=Options.Strength; Stamp.Falloff=Options.Falloff; Stamp.Direction=Direction; Stamp.Depth=0; Stamp.DeltaTime=Options.DeltaTime; Stamp.RegionPlane=Stamp.LocalFrame;
  if(bPinch||bTwist){Stamp.LocalFrame=FFrame3d(Center,Source->GetComponentTransform().InverseTransformVectorNoScale(BrushNormal).GetSafeNormal());Stamp.WorldFrame=FFrame3d(Options.Center,BrushNormal);Stamp.PrevLocalFrame=Stamp.LocalFrame;Stamp.PrevWorldFrame=Stamp.WorldFrame;Stamp.Depth=Depth;}
  if(bPlane)
  {
   const FTransform Transform=Source->GetComponentTransform();
   const FVector3d LocalNormal=Transform.InverseTransformVectorNoScale(PlaneNormal).GetSafeNormal();
   Stamp.RegionPlane=FFrame3d(Transform.InverseTransformPosition(PlaneOrigin),LocalNormal);
   FSculptBrushOptions NativeOptions;NativeOptions.ConstantReferencePlane=Stamp.RegionPlane;Op->ConfigureOptions(NativeOptions);
  }
  TArray<FVector3d> Positions; Positions.Reserve(Vertices.Num());for(int32 VID:Vertices)Positions.Add(Mesh.GetVertex(VID));
  Op->BeginStroke(&Mesh,Stamp,Vertices);
  if(bDrag){Stamp.LocalFrame.Origin=Source->GetComponentTransform().InverseTransformPosition(EndCenter);Stamp.WorldFrame.Origin=EndCenter;}
  Op->ApplyStamp(&Mesh,Stamp,Vertices,Positions); Op->EndStroke(&Mesh,Stamp,Vertices);
  int Changed=0;
  for (int I=0;I<Vertices.Num();++I)
  {
   if (!FMath::IsFinite(Positions[I].X)||!FMath::IsFinite(Positions[I].Y)||!FMath::IsFinite(Positions[I].Z)) return Fail(L,S,TEXT("Brush generated non-finite coordinates; source untouched"));
   if (Positions[I]!=Mesh.GetVertex(Vertices[I])) { Mesh.SetVertex(Vertices[I],Positions[I]); ++Changed; }
  }
  if (Changed>0)
  {
   if (Mesh.HasAttributes() && Mesh.Attributes()->NumSculptLayers()>0 && !Mesh.Attributes()->GetSculptLayers()->UpdateLayersFromMesh()) return Fail(L,S,TEXT("Could not update active sculpt layer; source untouched"));
   if(Mesh.HasAttributes()&&Mesh.Attributes()->NumSculptLayers()>0)
   {
    const auto* Layers=Mesh.Attributes()->GetSculptLayers();
    for(int VID:Mesh.VertexIndicesItr())
    {
     FVector3d Offset;Layers->GetLayer(static_cast<int32>(Options.Layer))->GetValue(VID,Offset);
     if(!FMath::IsFinite(Offset.X)||!FMath::IsFinite(Offset.Y)||!FMath::IsFinite(Offset.Z))return Fail(L,S,TEXT("Active sculpt layer offset overflow; source untouched"));
    }
   }
   FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
   if (!Commit(Source,MoveTemp(Mesh),S,Error)) return Fail(L,S,Error);
  }
  sol::table R=L.create_table(); R["changed_vertices"]=Changed; R["brush"]=Brush; R["section_boundaries_locked"]=Source->IsA<UMeshProviderModifier>(); return sol::make_object(L,R);
 });
 H.set_function("paint",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  UModifierComponent* Source=Resolve(Path); if (!Source) return Fail(L,S,TEXT("Stale source handle"));
  FString Error; FStampOptions Options;
  if (!Keys(O,{TEXT("channel"),TEXT("value"),TEXT("mode"),TEXT("center"),TEXT("radius"),TEXT("strength"),TEXT("falloff")},Error)||!ReadStamp(O,Options,Error)) return Fail(L,S,Error);
  const FString Channel=UTF8_TO_TCHAR(O.get_or("channel",std::string()).c_str()); const std::string Mode=O.get_or("mode",std::string("set")); double Value=0;
  if (!Number(O,"value",0,-1,1,Value,Error)) return Fail(L,S,Error);
  auto* Terrain=Source->GetAffectedMeshPartition();
  if (!Terrain||!Terrain->GetMeshPartitionDefinition()||!Terrain->GetMeshPartitionDefinition()->GetChannelNames().Contains(FName(*Channel))) return Fail(L,S,TEXT("Channel must exist in the terrain definition"));
  if (Mode!="set"&&Mode!="add") return Fail(L,S,TEXT("Paint mode must be set or add"));
  if (auto* Sculpt=Cast<UProjectMeshLayersModifier>(Source))
  {
   bool Found=false; for (const auto& E : Sculpt->GetChannelEntries()) if (E.ChannelName==FName(*Channel) && E.Method!=ESculptLayerSetWeightChannelMethod::Disabled) Found=true;
   if (!Found) return Fail(L,S,TEXT("Channel must be declared when creating this sculpt modifier; unrelated channels will not be discarded or implicitly added"));
  }
  FVector3d Center; double Radius; if (!LocalStamp(Source,Options,Center,Radius,Error)) return Fail(L,S,Error);
  FDynamicMesh3 Mesh; if (!Extract(Source,Mesh,Error)) return Fail(L,S,Error);
  Mesh.EnableAttributes(); FDynamicMeshWeightAttribute* Attribute=nullptr;
  for (int I=0;I<Mesh.Attributes()->NumWeightLayers();++I) if (Mesh.Attributes()->GetWeightLayer(I)->GetName()==FName(*Channel)) Attribute=Mesh.Attributes()->GetWeightLayer(I);
  if (!Attribute) { int I=Mesh.Attributes()->NumWeightLayers(); Mesh.Attributes()->SetNumWeightLayers(I+1); Attribute=Mesh.Attributes()->GetWeightLayer(I); Attribute->SetName(FName(*Channel)); }
  int Changed=0;
  for (int VID : Mesh.VertexIndicesItr())
  {
   const double Alpha=Options.Strength*Falloff(Mesh.GetVertex(VID),Center,Radius,Options.Falloff); if (Alpha==0) continue;
   const float Previous=WeightAt(Attribute,VID);
   const float Next=static_cast<float>(Mode=="add" ? FMath::Clamp(Previous+Value*Alpha,0.0,1.0) : FMath::Lerp(static_cast<double>(Previous),FMath::Clamp(Value,0.0,1.0),Alpha));
   if (Next!=Previous) { Attribute->SetScalarValue(VID,Next); ++Changed; }
  }
  if (Changed>0 && !Commit(Source,MoveTemp(Mesh),S,Error)) return Fail(L,S,Error);
  sol::table R=L.create_table(); R["changed_vertices"]=Changed; R["channel"]=Text(Channel); R["mode"]=Mode; return sol::make_object(L,R);
 });
 H.set_function("sample",[&L,&S,Path](sol::object,sol::table O)->sol::object {
  UModifierComponent* Source=Resolve(Path); if (!Source) return Fail(L,S,TEXT("Stale source handle"));
  FString Error; FVector Position;
  if (!Keys(O,{TEXT("position"),TEXT("channel")},Error)||!Vector(O,"position",FVector::ZeroVector,Position,Error)) return Fail(L,S,Error);
  FDynamicMesh3 Mesh; if (!Extract(Source,Mesh,Error)) return Fail(L,S,Error);
  const FVector Local=Source->GetComponentTransform().InverseTransformPosition(Position); int Closest=INDEX_NONE; double Distance=TNumericLimits<double>::Max();
  for (int VID : Mesh.VertexIndicesItr()) { double D=(Mesh.GetVertex(VID)-Local).SquaredLength(); if (D<Distance) {Distance=D;Closest=VID;} }
  sol::table R=L.create_table(); R["vertex_id"]=Closest; R["position"]=Vec(L,Source->GetComponentTransform().TransformPosition(Mesh.GetVertex(Closest))); R["vertex_count"]=Mesh.VertexCount(); R["triangle_count"]=Mesh.TriangleCount();
  const FString Channel=UTF8_TO_TCHAR(O.get_or("channel",std::string()).c_str());
  if (!Channel.IsEmpty())
  {
   bool Found=false;
   if (Mesh.HasAttributes()) for (int I=0;I<Mesh.Attributes()->NumWeightLayers();++I) if (Mesh.Attributes()->GetWeightLayer(I)->GetName()==FName(*Channel)) { R["weight"]=WeightAt(Mesh.Attributes()->GetWeightLayer(I),Closest); Found=true; }
   if (!Found) return Fail(L,S,TEXT("Requested weight channel is absent from source edit mesh"));
  }
  return sol::make_object(L,R);
 });
 H.set_function("remove",[&L,&S,Path](sol::object)->sol::object {
  auto* Sculpt=Cast<UProjectMeshLayersModifier>(Resolve(Path));
  if (!Sculpt || !Cast<AModifierActor>(Sculpt->GetOwner())) return Fail(L,S,TEXT("remove supports dedicated sculpt modifier actors only; base sections are protected"));
  if (!S.EnsureAssetEditable(Sculpt,TEXT("Remove terrain sculpt modifier"))) return sol::make_object(L,sol::lua_nil);
  AActor* Owner=Sculpt->GetOwner(); UPackage* Package=Owner->GetPackage(); const bool Dirty=Package->IsDirty();
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","RemoveTerrainSculpt","Remove terrain sculpt modifier")); Owner->Modify(); Sculpt->Modify();
  if (!EditorWorld()->EditorDestroyActor(Owner,true)) {Tx.Cancel();Package->SetDirtyFlag(Dirty);return Fail(L,S,TEXT("Could not remove sculpt modifier"));}
  return sol::make_object(L,true);
 });
 return H;
}
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> Docs {
  {TEXT("source:boundary_edges({offset?,limit?})"),TEXT("Read native base-source boundary edges in ascending native edge-ID order. Zero-based offset default0; limit1..512 default128. Returns items with edge_id, oriented vertex_ids pair, world positions pair and triangle_id, plus total/offset/limit/has_more. Rediscover IDs after every topology edit; pages are not a snapshot across mutations. Current editor world outside PIE; bounded source inspection."),TEXT("table or nil")},
  {TEXT("source:fill_hole({boundary_edge_id,frame,method?,center_attributes?,plane_tolerance?,material_slot,triangle_group,polygroup_values,uv_layers,color,minimal?,smooth?,timeout_seconds?,memory_mb?})"),TEXT("Cap one simple boundary loop. method defaults planar; ear_clip_3d and fan allow nonplanar boundaries. Fan uses the native arithmetic boundary center for loops with4+ vertices, adding one vertex and one triangle per edge; triangular loops add one face without a center. center_attributes is fan-only: boundary_average(default) averages legacy RGB/UV/named weights and normalizes the mean legacy normal with a geometric fallback; native_defaults keeps native UnitY/white/zero-UV/zero-weight defaults. Existing vertices are unchanged. These synchronous modes require a simple nondegenerate projection into frame world origin/normal/x_axis. plane_tolerance defaults0.01cm for planar and must be absent for ear_clip_3d and fan. Explicit material_slot, triangle_group and every named polygroup value; uv_layers supplies scale_cm and offset={u,v} for each existing UV layer; color={r,g,b,a}. Existing vertex channels remain unchanged; center attribute averaging is a binding extension, not native fan behavior. Cap overlays are separate from adjacent seams. Crossing or intersecting caps and unsupported attribute layouts refuse. Cap tangents follow actual per-triangle UV derivatives. Returns method,source_id,changed,saved=false,boundary_vertices,maximum_plane_deviation,added_triangle_ids,added_vertex_ids,color_overlay_created and center_attributes for fan. A fan whose arithmetic center produces overlapping or reversed faces refuses without relocating the center. Rediscover boundary IDs after edits. Explicit save/build separately. method=minimal or smooth instead queues the corresponding native filler in an isolated worker and returns a job table. Poll mesh_terrain_edit_status(id), then explicitly call mesh_terrain_edit_apply(id) when ready; mesh_terrain_edit_cancel(id) cancels without editing the source. Supply the same explicit cap attributes; plane_tolerance and center_attributes are invalid for worker methods. Native new-vertex weight defaults/interpolation apply. Unrestricted smooth may modify neighboring geometry. Apply refuses if the source, transform, world or materials changed since queueing. See MeshTerrainNativeFillJobs for mode options and resource limits."),TEXT("table or nil")},
  {TEXT("source:weld({keep_vertices,discard_vertices,max_distance,interpolation?,allow_triangle_deletion?})"),TEXT("Weld two open ordered boundary spans on one native base source. Dense arrays of2..512 unique native vertex IDs. Native winding determines reverse pairing, independently of input traversal. Unequal spans are equalized by splitting the longest edges on the shorter span. max_distance1e-6..1e8 world cm is checked for each resulting native pair. interpolation0..1 defaults0 (kept positions/weights); intermediate values blend positions and vertex weights. Overlay seams remain separate. allow_triangle_deletion defaultsfalse and is independently enforced despite a native flag defect. Partial seams, invalid geometry and nonpositive-area output refuse before commit. Returns counts and added/removed vertex/triangle IDs; rediscover surviving IDs afterward. Same ownership and attribute limits as split; complete staging, Undo/Redo, no save/build. Cross-source welding requires explicit merge first; no hole filling."),TEXT("table or nil")},
  {TEXT("source:resection({cells={x,y,z},bounds={min={x,y,z},max={x,y,z}}})"),TEXT("Loaded native base source only. Assigns whole triangles by world centroid; no clipping, cap, welding, save or build. Explicit integer cell counts1..64 each, product<=64; finite world bounds within +/-100000000cm must contain every source vertex. Flat bounds require one cell on that axis. Internal boundaries select the higher cell, outer maximum the last cell. Zero-based cell coordinates sorted x/y/z; first occupied cell retains original actor identity/transform and other occupied cells create sources. One occupied cell is a clean no-op. Complete old_id/new_id triangle maps per section. Preserves supported split attributes/materials/common metadata, with aggregate65536 vertices after boundary/fan duplication. Full staging precedes writes; incomplete compensation reports surviving sources and preserves Undo."),TEXT("{retained_source_id,changed,saved=false,sections={{cell={x,y,z},source_id,triangle_map={{old_id,new_id}}}}} or nil")},
  {TEXT("source:add_layer({name?,weight?}) / remove_layer({index}) / move_layer({index,to}) / merge_layers({first,last})"),TEXT("Projected sculpt modifiers only. One-based editable indices exclude protected base layer; at most32 editable layers and at least1 retained. Add appends zero displacement with weight1 by default. Remove discards that layer's contribution. Move preserves shape and moves name/weight with offsets. Merge combines an inclusive contiguous range using current weights, retaining first layer name/weight and current shape; first<last and first weight nonzero required. Indices shift after removal/move/merge. All operations support ordinary Undo. Stage complete bounded geometry before changing the source; no-op move is read-only."),TEXT("boolean or nil")},
  {TEXT("open_mesh_terrain_source(modifier_id)"),TEXT("Open base section or sculpt modifier. Additional sculpt brushes: move/kelvin_pull/kelvin_sharp_pull require end_center (world cm, displacement <=4radius), reject strength/delta_time/direction. Native move is initial falloff times drag; Kelvin pulls integrate native elasticity3steps. pinch requires world normal, depth[-1,1] optional; strength[0,1], delta_time[.001,1] default.03. kelvin_scale/kelvin_twist use kelvin_strength[0,10] default.5 instead of strength/delta_time, direction+/-1; twist requires world normal axis. Native Kelvin material constants1/1 and integration3steps. Methods: merge({source_ids={exact other provider paths}}) retains this source and consumes1..15 others; same terrain/level/priority/layer/disabled/runtimegrid/spatial flag required; plain canonically attached childless actors. Matching indexed overlay/legacy layouts, deterministic material union, named weight/polygroup union with missing values0; no weld. Returns retained_source_id, consumed_source_ids, triangle_maps entries with source_id and triangles old_id/new_id. Own root transaction only: ordinary execute_script commits earlier edits at an explicit in-memory checkpoint after full preflight, then isolates merge; external nested execution refuses. A later script failure cannot roll back the preceding checkpoint or successful merge. Failure attempts native Undo recovery and reports incomplete recovery explicitly. No save/build. split({triangle_ids={native zero-based IDs},label?}) for a nonempty proper subset of an exact loaded base source, preserving original identity and creating one source; returns original_source_id/new_source_id and retained_triangle_map/new_triangle_map arrays of old_id/new_id. Plain source owners with no parent or their canonical terrain parent only; no data-layer/content-bundle/external-data-layer membership. Runtime grid/spatial flag retained; incompatible current spawn context refuses with compensation. No plane cutting/welding; point-shared disconnected fans receive duplicated vertices with their attributes, and unused unreferenced vertices are discarded. Full material slots, vertex/overlay attributes, base groups and named weights retained, subject to component-copy supported attribute limits. Aggregate65536 vertices after boundary duplication. Failure compensation preserves Undo if incomplete. No save/build. Other methods: info(), list_layers(), configure_layer({index,name?,weight?}), sculpt({brush='inflate'|'smooth'|'plane'|'flatten'|'erase_layer',center={x,y,z},radius,strength?,falloff?,delta_time?,layer?,direction?,plane_origin?,plane_normal?,side?}), paint({channel,value,mode='set'|'add',center,radius,strength?,falloff?}), sample({position,channel?}), remove(). Coordinates and radius use world cm; coordinates must be finite within +/-100000000. radius: 0.01..100000, default250; strength/falloff:0..1, default0.5; delta_time:0.001..1 seconds, default0.03 (one native stamp); direction:scalar +1 or -1; layer:integer1..32 and must exist with nonzero weight. Inflate maximum movement per stamp is 2*strength*radius*delta_time along normals (0.03 seconds matches native tool stamping); Explicit duration scales displacement equivalently to multiple native stamps, with peak magnitude 2*radius*strength*delta_time; it does not iterate intermediate geometry. Smooth uses normalized strength in one native iteration and ignores delta_time. erase_layer requires a projected editable layer with nonzero weight and moves toward the weighted sum of all OTHER layers by strength*radius*delta_time with falloff, clamped at that shape. It preserves other layers/channels; it is not a global reset and rejects direction. Paint value:-1..1, outputs clamped0..1; Set interpolates, Add increments. Layer names:1..128chars; weight:-100..100. Single deterministic stamps; base section boundaries locked. Maximum65536 vertices/131072 triangles and128 upstream modifiers; positive uniform scale required. Plane/flatten require explicit world plane_origin and nonzero plane_normal x/y/z tables; side=both|push_down|pull_towards (relative to plane normal); direction is rejected for plane brushes. Plane uses native fixed-plane speed 6*radius*strength*delta_time; flatten uses 5*strength*delta_time. Both clamp toward the plane with native falloff; no automatic ROI-plane fitting, view plane, height-flatten or other brush/topology coverage."),TEXT("source handle or nil")},
  {TEXT("create_mesh_terrain_sculpt(terrain_path,{location?,extents?,projection_distance?,name?,channels?})"),TEXT("Create BrushModifier with one editable sculpt layer. channels:array of at most24 {name,method='set'|'add'} entries referencing unique definition channels. extents:positive half-size cm, default500 per axis, max10000. projection_distance:0.01..10000cm, default500. name:1..128chars, defaultSculptLayer. method controls projection onto terrain; paint mode edits stored modifier weights. Bounded native stack extraction requires enabled loaded base sections under the edit bounds. Current adapter requires an editor with rendering enabled."),TEXT("source handle or nil")}
 }; return Docs;
}
void BindLua(sol::state& L,FLuaSessionData& S)
{
 using namespace UE::MeshPartition;
 using namespace UE::Geometry;
 L.set_function("open_mesh_terrain_source",[&L,&S](std::string Id)->sol::object { auto* C=Resolve(UTF8_TO_TCHAR(Id.c_str())); return C ? sol::make_object(L,Handle(L,S,C)) : Fail(L,S,TEXT("Expected an exact loaded base-section or sculpt-modifier component path")); });
 L.set_function("create_mesh_terrain_sculpt",[&L,&S](std::string TerrainPath,sol::optional<sol::table> Input)->sol::object {
  UWorld* World=EditorWorld(); auto* Terrain=FindObject<AMeshPartition>(nullptr,UTF8_TO_TCHAR(TerrainPath.c_str()));
  if (!World||!IsValid(Terrain)||Terrain->GetWorld()!=World||!Terrain->GetMeshPartitionDefinition()) return Fail(L,S,TEXT("Expected a loaded terrain with definition outside PIE"));
  sol::table O=Input ? *Input : L.create_table(); FString Error; FVector Location,Extents; double ProjectionDistance=500;
  if (!Keys(O,{TEXT("location"),TEXT("extents"),TEXT("projection_distance"),TEXT("name"),TEXT("channels")},Error)||!Vector(O,"location",Terrain->GetActorLocation(),Location,Error)||!Vector(O,"extents",FVector(500),Extents,Error)||!Number(O,"projection_distance",500,.01,10000,ProjectionDistance,Error)) return Fail(L,S,Error);
  if (Extents.GetMin()<=0||Extents.GetMax()>10000) return Fail(L,S,TEXT("extents must be positive half-size cm, at most 10000 per axis"));
  const FString Name=UTF8_TO_TCHAR(O.get_or("name",std::string("SculptLayer")).c_str()); if (Name.IsEmpty()||Name.Len()>128) return Fail(L,S,TEXT("name must have 1..128 characters"));
  TArray<FSculptLayerModifierWeightAttributeEntry> Entries; TSet<FName> Names;
  sol::optional<sol::table> Channels=O.get<sol::optional<sol::table>>("channels");
  if (Channels)
  {
   if (Channels->size()>24) return Fail(L,S,TEXT("At most 24 channels supported"));
   for (const auto& Pair : *Channels)
   {
    if (!Pair.first.is<int>()||!Pair.second.is<sol::table>()) return Fail(L,S,TEXT("channels must be an array of channel tables"));
    sol::table Row=Pair.second.as<sol::table>(); if (!Keys(Row,{TEXT("name"),TEXT("method")},Error)) return Fail(L,S,Error);
    FName Channel(UTF8_TO_TCHAR(Row.get_or("name",std::string()).c_str())); std::string Method=Row.get_or("method",std::string("set"));
    if (Names.Contains(Channel)||!Terrain->GetMeshPartitionDefinition()->GetChannelNames().Contains(Channel)||(Method!="set"&&Method!="add")) return Fail(L,S,TEXT("Channel names must be unique definition channels; method must be set or add"));
    Names.Add(Channel); auto& E=Entries.AddDefaulted_GetRef(); E.ChannelName=FChannelName(Channel); E.Method=Method=="add" ? ESculptLayerSetWeightChannelMethod::Add : ESculptLayerSetWeightChannelMethod::Set; E.bClampRange=true;
   }
  }
  if (!CanEvaluateSculpt(Error)) return Fail(L,S,Error);
  if (!S.EnsureAssetEditable(Terrain,TEXT("Create sculpt modifier"))||!S.EnsureAssetEditable(World->PersistentLevel,TEXT("Create sculpt modifier"))) return sol::make_object(L,sol::lua_nil);
  UPackage* LevelPackage=World->PersistentLevel->GetPackage(); const bool LevelDirty=LevelPackage->IsDirty(); UPackage* TerrainPackage=Terrain->GetPackage(); const bool TerrainDirty=TerrainPackage->IsDirty();
  FScopedTransaction Tx(NSLOCTEXT("NeoStack","CreateTerrainSculpt","Create terrain sculpt modifier")); World->PersistentLevel->Modify(); Terrain->Modify();
  FActorSpawnParameters Params; Params.ObjectFlags=RF_Transactional; Params.bCreateActorPackage=true;
  auto* Actor=World->SpawnActor<AModifierActor>(AModifierActor::StaticClass(),FTransform(Location),Params);
  if (!Actor) {Tx.Cancel();LevelPackage->SetDirtyFlag(LevelDirty);TerrainPackage->SetDirtyFlag(TerrainDirty);return Fail(L,S,TEXT("Could not spawn sculpt actor"));}
  Actor->Modify(); Actor->bIsEditorOnlyActor=true; Actor->SetActorLabel(TEXT("MeshTerrainSculpt"));
  auto* Sculpt=NewObject<UProjectMeshLayersModifier>(Actor,TEXT("SculptModifier"),RF_Transactional); Sculpt->Modify(); Sculpt->SetupAttachment(Actor->GetRootComponent()); Sculpt->OnComponentCreated(); Actor->AddInstanceComponent(Sculpt); Actor->Modifier=Sculpt;
  Sculpt->SetEditVolumeExtents(Extents); Sculpt->SetClosestPointProjection(ProjectionDistance); Sculpt->SetChannelEntries(Entries); Sculpt->RegisterComponent(); Sculpt->BP_SetAffectedMegaMesh(Terrain);
  FDynamicMesh3 Mesh;
  if (!Extract(Sculpt,Mesh,Error))
  {
   UPackage* ActorPackage=Actor->GetPackage(); World->EditorDestroyActor(Actor,true); Tx.Cancel(); ActorPackage->SetDirtyFlag(false); LevelPackage->SetDirtyFlag(LevelDirty); TerrainPackage->SetDirtyFlag(TerrainDirty); return Fail(L,S,Error);
  }
  Mesh.Attributes()->GetSculptLayers()->GetLayer(1)->SetName(FName(*Name)); Sculpt->ApplyEditWithMesh(Mesh); Actor->MarkPackageDirty();
  return sol::make_object(L,Handle(L,S,Sculpt));
 });
}
}
#endif
