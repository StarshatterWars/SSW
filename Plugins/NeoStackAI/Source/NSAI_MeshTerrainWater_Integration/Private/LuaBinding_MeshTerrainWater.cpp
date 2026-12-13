#include "MeshTerrainWaterBinding.h"
#if WITH_NSAI_MESHTERRAINWATER_INTEGRATION
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionWaterModifier.h"
#include "WaterBodyActor.h"
#include "WaterBodyComponent.h"
#include "WaterSplineComponent.h"
#include "WaterSplineMetadata.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "Modules/ModuleManager.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
namespace NSAIMeshTerrainWater
{
namespace
{
#if WITH_DEV_AUTOMATION_TESTS
bool FailAttachForTest=false;
#endif
UWorld* World(){return IsInGameThread()&&GEditor&&!GEditor->PlayWorld&&!GIsTransacting?GEditor->GetEditorWorldContext().World():nullptr;}
std::string Text(const FString& S){return TCHAR_TO_UTF8(*S);}
sol::object Fail(sol::state& L,FLuaSessionData& S,const FString& E){S.Log(TEXT("[FAIL] water_terrain -> ")+E);return sol::make_object(L,sol::lua_nil);}
bool Finite(double V,double Min=-1e7,double Max=1e7){return FMath::IsFinite(V)&&V>=Min&&V<=Max;}
bool FiniteVector(const FVector& V){return Finite(V.X)&&Finite(V.Y)&&Finite(V.Z);}
bool Keys(sol::table O,const TSet<FString>& Allowed,FString& E)
{for(auto P:O)if(!P.first.is<std::string>()||!Allowed.Contains(UTF8_TO_TCHAR(P.first.as<std::string>().c_str()))){E=TEXT("Unknown water terrain option");return false;}return true;}
bool Number(sol::table O,const char* Key,double Default,double Min,double Max,double& V,FString& E)
{sol::object X=O[Key];V=Default;if(X.valid()&&X!=sol::lua_nil){if(!X.is<double>()){E=TEXT("Expected numeric option");return false;}V=X.as<double>();}if(!Finite(V,Min,Max)){E=TEXT("Numeric water terrain option outside finite supported range");return false;}return true;}
AWaterBody* Body(const std::string& Path)
{auto* A=FindObject<AWaterBody>(nullptr,UTF8_TO_TCHAR(Path.c_str()));return IsValid(A)&&A->GetWorld()==World()&&!A->IsActorBeingDestroyed()?A:nullptr;}
UE::MeshPartition::UWaterModifier* Modifier(const std::string& Path)
{auto* C=FindObject<UE::MeshPartition::UWaterModifier>(nullptr,UTF8_TO_TCHAR(Path.c_str()));return IsValid(C)&&IsValid(C->GetOwner())&&C->GetWorld()==World()&&!C->GetOwner()->IsActorBeingDestroyed()?C:nullptr;}
double Distance(UE::MeshPartition::UWaterModifier* C)
{auto* P=FindFProperty<FDoubleProperty>(UE::MeshPartition::UWaterModifier::StaticClass(),TEXT("MaxZDistance"));return P?P->GetPropertyValue_InContainer(C):0;}
struct FDirty
{
 TMap<UPackage*,bool> Values;
 void Add(UObject* O){if(O)for(UPackage* P:{O->GetPackage(),O->GetOutermost()})if(P&&!Values.Contains(P))Values.Add(P,P->IsDirty());}
 void Restore(){for(auto Pair:Values)Pair.Key->SetDirtyFlag(Pair.Value);}
};
struct FOptions {double MaxZ=10000,Priority=0;bool Disabled=false;FName Layer;};
bool Options(sol::table O,UE::MeshPartition::UWaterModifier* C,UE::MeshPartition::AMeshPartition* T,FOptions& Out,FString& E)
{
 if(!Keys(O,{TEXT("max_z_distance"),TEXT("priority"),TEXT("layer"),TEXT("disabled")},E)||
    !Number(O,"max_z_distance",C?Distance(C):10000,.01,1e6,Out.MaxZ,E)||!Number(O,"priority",C?C->GetPriority():0,-1e6,1e6,Out.Priority,E))return false;
 sol::object V=O["disabled"];if(V.valid()&&V!=sol::lua_nil&&!V.is<bool>()){E=TEXT("disabled must be boolean");return false;}Out.Disabled=O.get_or("disabled",C?C->GetIsDisabledFlag():false);
 V=O["layer"];Out.Layer=C?C->GetPriorityLayer():NAME_None;
 if(V.valid()&&V!=sol::lua_nil)
 {
  if(!V.is<std::string>()){E=TEXT("layer must be a terrain definition priority layer name");return false;}
  Out.Layer=FName(UTF8_TO_TCHAR(V.as<std::string>().c_str()));
  if(!T->GetMeshPartitionDefinition()||!T->GetMeshPartitionDefinition()->GetModifierTypePriorities().Contains(Out.Layer)){E=TEXT("layer is absent from the terrain definition");return false;}
 }
 return true;
}
void Apply(UE::MeshPartition::UWaterModifier* C,const FOptions& O)
{C->SetMaxZDistance(O.MaxZ);C->SetPriority(O.Priority);C->SetPriorityLayer(O.Layer);C->SetIsDisabledFlag(O.Disabled);}
void Notify(UE::MeshPartition::AMeshPartition* T,const TArray<FBox>& Bounds)
{if(IsValid(T))if(auto* E=Cast<UE::MeshPartition::UMeshPartitionEditorComponent>(T->GetMeshPartitionComponent())){E->OnModifierAssigned();E->UpdateModifierList();E->OnBoundsChanged(Bounds,UE::MeshPartition::EChangeType::StateChange);}}
bool Editable(AWaterBody* B,UE::MeshPartition::AMeshPartition* T,FLuaSessionData& S)
{return S.EnsureAssetEditable(B,TEXT("Water terrain attachment"))&&S.EnsureAssetEditable(T,TEXT("Water terrain attachment"));}
sol::table Info(sol::state& L,UE::MeshPartition::UWaterModifier* C)
{
 sol::table R=L.create_table();R["id"]=Text(C->GetPathName());R["body_path"]=Text(C->GetOwner()->GetPathName());
 auto* T=C->GetAffectedMeshPartition();R["terrain_path"]=T?Text(T->GetPathName()):std::string();R["class_path"]=Text(C->GetClass()->GetPathName());
 R["max_z_distance"]=Distance(C);R["priority"]=C->GetPriority();R["layer"]=Text(C->GetPriorityLayer().ToString());
 R["disabled"]=C->GetIsDisabledFlag();R["affects_landscape"]=C->IsEnabled();R["effective_enabled"]=C->IsEnabled()&&!C->IsDisabled();R["registered"]=C->IsRegistered();
 FString E;R["body_valid"]=ValidateBody(Cast<AWaterBody>(C->GetOwner()),E);R["validation_error"]=Text(E);return R;
}
}
#if WITH_DEV_AUTOMATION_TESTS
void SetAttachFailureForTest(bool Enabled){FailAttachForTest=Enabled;}
#endif
bool ValidateBody(AWaterBody* B,FString& Error)
{
 auto Bad=[&](const TCHAR* E){Error=E;return false;};
 if(!IsValid(B)||!World()||B->GetWorld()!=World()||B->IsActorBeingDestroyed())return Bad(TEXT("Expected exact loaded water body in editor world outside PIE"));
 const auto Type=B->GetWaterBodyType();
 if(Type==EWaterBodyType::Ocean)return Bad(TEXT("Native MeshPartitionWater Ocean modifier has no deformation operation"));
 if(Type!=EWaterBodyType::Lake&&Type!=EWaterBodyType::River)return Bad(TEXT("Only native lake and river bodies support this bridge"));
 UWaterBodyComponent* C=B->GetWaterBodyComponent();UWaterSplineComponent* S=C?C->GetWaterSpline():nullptr;
 if(!C||!S||C->GetComponentTransform().ContainsNaN()||S->GetComponentTransform().ContainsNaN())return Bad(TEXT("Water body requires initialized finite component and spline"));
 if(S->GetComponentScale().GetMin()<=0)return Bad(TEXT("Water spline scale must be positive"));
 const int32 N=S->GetNumberOfSplinePoints();
 if(N>64||N<(Type==EWaterBodyType::Lake?3:2)||S->GetNumberOfSplineSegments()<(Type==EWaterBodyType::Lake?3:1)||
    (Type==EWaterBodyType::Lake&&!S->IsClosedLoop())||(Type==EWaterBodyType::River&&S->IsClosedLoop()))return Bad(TEXT("Lake requires closed >=3-point spline; river requires open >=2-point spline; at most64 points"));
 const FSplineCurves Curves=S->GetSplineCurves();
 for(int32 I=0;I<Curves.Position.Points.Num();++I)
 {
  const auto& P=Curves.Position.Points[I];
  if(!Finite(P.InVal)||!FiniteVector(P.OutVal)||!FiniteVector(P.ArriveTangent)||!FiniteVector(P.LeaveTangent)||
     (I>0&&P.InVal<=Curves.Position.Points[I-1].InVal))return Bad(TEXT("Spline position keys and tangents must be finite and ordered"));
 }
 for(const auto& P:Curves.Rotation.Points)if(!Finite(P.InVal)||P.OutVal.ContainsNaN()||P.ArriveTangent.ContainsNaN()||P.LeaveTangent.ContainsNaN()||!Finite(P.OutVal.SizeSquared(),.000001,1e6))return Bad(TEXT("Spline rotation keys must be finite nonzero quaternions"));
 for(const auto& P:Curves.Scale.Points)if(!Finite(P.InVal)||!FiniteVector(P.OutVal)||!FiniteVector(P.ArriveTangent)||!FiniteVector(P.LeaveTangent)||P.OutVal.GetMin()<=0)return Bad(TEXT("Spline scale keys must be finite and positive"));
 for(const auto& P:Curves.ReparamTable.Points)if(!Finite(P.InVal,0,1e6)||!Finite(P.OutVal)||!Finite(P.ArriveTangent)||!Finite(P.LeaveTangent))return Bad(TEXT("Spline reparameterization table must be finite"));
 for(int32 I=0;I<N;++I)
  if(!FiniteVector(S->GetLocationAtSplinePoint(I,ESplineCoordinateSpace::World))||!FiniteVector(S->GetTangentAtSplinePoint(I,ESplineCoordinateSpace::World)))return Bad(TEXT("Spline positions/tangents must be finite within +/-100km"));
 if(!Finite(S->GetSplineLength(),.01,1e6)||!FiniteVector(S->DefaultUpVector)||S->DefaultUpVector.IsNearlyZero())return Bad(TEXT("Spline must have finite nonzero length <=10km and nonzero default up vector"));
 const auto& H=C->GetWaterHeightmapSettings();const auto& Curve=C->CurveSettings;
 if(H.FalloffSettings.FalloffMode!=EWaterBrushFalloffMode::Width||!Finite(H.FalloffSettings.FalloffWidth,.01,1e6)||!Finite(H.FalloffSettings.EdgeOffset)||!Finite(H.FalloffSettings.ZOffset)||
    !Finite(Curve.CurveRampWidth,.01,1e6)||!Finite(Curve.ChannelDepth,0,1e6)||!Finite(Curve.ChannelEdgeOffset))return Bad(TEXT("Bridge requires finite Width-mode falloff and positive ramp/falloff widths; depth0..10km"));
 if(H.FalloffSettings.FalloffWidth+H.FalloffSettings.EdgeOffset<0)return Bad(TEXT("Falloff width plus edge offset must not be negative"));
 for(const auto& Pair:C->GetLayerWeightmapSettings())
  if(!Finite(Pair.Value.FalloffWidth,.01,1e6)||!Finite(Pair.Value.EdgeOffset)||Pair.Value.FalloffWidth+Pair.Value.EdgeOffset<0)return Bad(TEXT("Water weight layers require finite positive falloff widths and valid bounds"));
 UWaterSplineMetadata* Meta=C->GetWaterSplineMetadata();
 if(Type==EWaterBodyType::River)
 {
  if(!Meta||Meta->RiverWidth.Points.Num()!=N||Meta->Depth.Points.Num()!=N)return Bad(TEXT("River requires width/depth metadata matching spline points"));
  for(int32 I=0;I<N;++I)
  {
   const auto& W=Meta->RiverWidth.Points[I];const auto& D=Meta->Depth.Points[I];
   if(W.InVal!=Curves.Position.Points[I].InVal||D.InVal!=Curves.Position.Points[I].InVal||!Finite(W.InVal)||!Finite(D.InVal)||!Finite(W.OutVal,.01,1e6)||!Finite(D.OutVal,0,1e6)||!Finite(W.ArriveTangent)||!Finite(W.LeaveTangent)||!Finite(D.ArriveTangent)||!Finite(D.LeaveTangent)||
      (I>0&&(W.InVal<=Meta->RiverWidth.Points[I-1].InVal||D.InVal<=Meta->Depth.Points[I-1].InVal)))return Bad(TEXT("River metadata values/tangents/keys must be finite, ordered and width positive"));
  }
 }
 TArray<FVector> Points;TArray<double> Distances;
 if(!S->ConvertSplineToPolyLineWithDistances(ESplineCoordinateSpace::World,100,Points,Distances)||Points.Num()<2||Points.Num()>65536||Points.Num()!=Distances.Num())return Bad(TEXT("Water spline failed bounded polyline sampling"));
 double Area=0;
 for(int32 I=0;I<Points.Num();++I)
 {
  if(!FiniteVector(Points[I])||!Finite(Distances[I],0,1e6))return Bad(TEXT("Sampled spline geometry is non-finite or exceeds bounds"));
  if(I>0){if(Distances[I]<=Distances[I-1]||(Points[I]-Points[I-1]).IsNearlyZero())return Bad(TEXT("Sampled spline contains degenerate spans"));Area+=Points[I-1].X*Points[I].Y-Points[I].X*Points[I-1].Y;}
  if(Type==EWaterBodyType::River){const float Key=S->GetInputKeyValueAtDistanceAlongSpline(Distances[I]);if(!Finite(Meta->RiverWidth.Eval(Key),.01,1e6)||!Finite(Meta->Depth.Eval(Key),0,1e6))return Bad(TEXT("Interpolated river width/depth outside safe range"));}
 }
 if(Type==EWaterBodyType::Lake&&(Points.Num()<4||Points[0]!=Points.Last()||FMath::Abs(Area)<.01))return Bad(TEXT("Lake sampled polygon must be closed with nonzero XY area"));
 return true;
}
const TArray<FLuaFunctionDoc>& GetLuaDocs()
{
 static const TArray<FLuaFunctionDoc> D{
 {TEXT("water_terrain_attach(body_path,terrain_path,{max_z_distance?,priority?,layer?,disabled?}?)"),TEXT("Attach one native Lake/River modifier owned by an existing water body. Exact loaded paths, same level, initialized WP terrain, valid finite spline/metadata, Width-mode positive height/weight falloff required. Ocean native adapter is inert and refused. Options: max_z_distance .01..1000000cm(default10000), priority +/-1000000(default0), layer existing definition priority name, disabled boolean(defaultfalse). Existing identical association/options returns same component; conflicting association/options refused (use configure). Does not change AffectsLandscape, author body geometry, save or build."),TEXT("attachment info or nil")},
 {TEXT("water_terrain_info(component_path)"),TEXT("Inspect exact loaded attachment and effective enable state; returns body_valid/validation_error without changing source."),TEXT("table or nil")},
 {TEXT("water_terrain_configure(component_path,{max_z_distance?,priority?,layer?,disabled?})"),TEXT("Stage validated modifier options then notify old+new bounds. Revalidates native body preconditions before enabling/configuring. Exact {disabled=true} is recovery: uses cached footprint history without evaluating current bounds; Undo restores the old enabled flag, so repair malformed body data before Undo. Does not change Water body settings. Generic Water/spline edits after attachment are not yet guaranteed bridge-safe."),TEXT("info or nil")},
 {TEXT("water_terrain_detach(component_path)"),TEXT("Remove only the instanced terrain modifier, keeping the water actor/spline. Transactional native component unregister/destroy and old-bounds notification; explicit save_all_levels persists deletion."),TEXT("true or nil")}
 };return D;
}
void BindLua(sol::state& L,FLuaSessionData& S)
{
 using namespace UE::MeshPartition;
 L.set_function("water_terrain_info",[&L,&S](std::string P)->sol::object{auto* C=Modifier(P);return C?sol::make_object(L,Info(L,C)):Fail(L,S,TEXT("Attachment not found in current editor world"));});
 L.set_function("water_terrain_attach",[&L,&S](std::string BPath,std::string TPath,sol::optional<sol::table> Input)->sol::object
 {
  AWaterBody* B=Body(BPath);auto* T=FindObject<AMeshPartition>(nullptr,UTF8_TO_TCHAR(TPath.c_str()));FString E;
  if(!ValidateBody(B,E))return Fail(L,S,E);
  if(!IsValid(T)||T->GetWorld()!=World()||T->IsActorBeingDestroyed()||T->GetLevel()!=B->GetLevel()||!World()->GetWorldPartition()||!T->GetMeshPartitionDefinition()||!Cast<UMeshPartitionEditorComponent>(T->GetMeshPartitionComponent()))return Fail(L,S,TEXT("Terrain must be initialized, loaded in same WP world and level as water body"));
  sol::table O=Input?*Input:L.create_table();TArray<UWaterModifier*> Existing;B->GetComponents<UWaterModifier>(Existing);
  if(Existing.Num()>1)return Fail(L,S,TEXT("Multiple native water terrain modifiers require manual resolution"));
  UWaterModifier* Old=Existing.IsEmpty()?nullptr:Existing[0];FOptions Values;
  const TCHAR* ClassPath=B->GetWaterBodyType()==EWaterBodyType::Lake?TEXT("/Script/MeshPartitionWater.LakeModifier"):TEXT("/Script/MeshPartitionWater.RiverModifier");
  if(Old&&(!Old->IsRegistered()||Old->GetClass()->GetPathName()!=ClassPath))return Fail(L,S,TEXT("Existing modifier class/registration does not match this body"));
  if(!Options(O,Old,T,Values,E))return Fail(L,S,E);
  if(Old){if(Old->GetAffectedMeshPartition()!=T)return Fail(L,S,TEXT("Water body is already attached to another terrain"));if(Values.MaxZ!=Distance(Old)||Values.Priority!=Old->GetPriority()||Values.Layer!=Old->GetPriorityLayer()||Values.Disabled!=Old->GetIsDisabledFlag())return Fail(L,S,TEXT("Existing attachment differs; use water_terrain_configure"));auto R=Info(L,Old);R["created"]=false;return sol::make_object(L,R);}
  if(!Editable(B,T,S))return sol::make_object(L,sol::lua_nil);
  if(!FModuleManager::Get().LoadModule(TEXT("MeshPartitionWater")))return Fail(L,S,TEXT("Native MeshPartitionWater module unavailable"));
  UClass* Class=FindObject<UClass>(nullptr,ClassPath);
  if(!Class||!Class->IsChildOf(UWaterModifier::StaticClass())||Class->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated|CLASS_NewerVersionExists))return Fail(L,S,TEXT("Native concrete water modifier class unavailable"));
  auto* Parent=B->GetWaterBodyComponent();FDirty Dirty;Dirty.Add(B);Dirty.Add(T);Dirty.Add(Parent);
  const bool Own=!GEditor->IsTransactionActive();FScopedTransaction Tx(NSLOCTEXT("NeoStack","AttachWaterTerrain","Attach Water to Mesh Terrain"));
  B->Modify();Parent->Modify();T->Modify();
  auto* C=NewObject<UWaterModifier>(B,Class,NAME_None,RF_Transactional);C->Modify();C->SetIgnoreChanged(true);C->SetAffectedMeshPartition(T);Apply(C,Values);B->AddInstanceComponent(C);C->AttachToComponent(Parent,FAttachmentTransformRules::KeepWorldTransform);C->RegisterComponent();C->SetIgnoreChanged(false);
  bool Registered=C->IsRegistered()&&C->GetAttachParent()==Parent;
#if WITH_DEV_AUTOMATION_TESTS
  Registered=Registered&&!FailAttachForTest;
#endif
  if(!Registered)
  {
   const auto Bounds=C->ComputeBounds();C->DestroyComponent();Notify(T,Bounds);
   if(!B->GetInstanceComponents().Contains(C)&&!C->IsRegistered()){Dirty.Restore();if(Own)Tx.Cancel();return Fail(L,S,TEXT("Attachment failed; owned component removed and dirty state restored"));}
   return Fail(L,S,TEXT("Attachment failed and native cleanup incomplete; Undo retained"));
  }
  C->OnChanged(C->ComputeBounds(),EChangeType::StateChange);Notify(T,C->ComputeBounds());B->MarkPackageDirty();auto R=Info(L,C);R["created"]=true;return sol::make_object(L,R);
 });
 L.set_function("water_terrain_configure",[&L,&S](std::string P,sol::table O)->sol::object
 {
  auto* C=Modifier(P);auto* B=C?Cast<AWaterBody>(C->GetOwner()):nullptr;auto* T=C?C->GetAffectedMeshPartition():nullptr;FString E;
  if(!C||!IsValid(T)||T->GetWorld()!=World())return Fail(L,S,TEXT("Valid loaded water terrain attachment required"));
  // Recovery must not invoke SetIsDisabledFlag: that setter evaluates ComputeBounds.
  sol::object Disabled=O["disabled"];int32 OptionCount=0;for(auto It=O.begin();It!=O.end();++It){++OptionCount;}
  if(OptionCount==1&&Disabled.is<bool>()&&Disabled.as<bool>())
  {
   if(C->GetIsDisabledFlag())return sol::make_object(L,Info(L,C));
   auto* Property=FindFProperty<FBoolProperty>(UModifierComponent::StaticClass(),TEXT("bIsDisabled"));
   if(!B||!Property)return Fail(L,S,TEXT("Native serialized disabled property unavailable"));
   if(!Editable(B,T,S))return sol::make_object(L,sol::lua_nil);
   FScopedTransaction Tx(NSLOCTEXT("NeoStack","DisableWaterTerrain","Disable Water Terrain modifier"));
   B->Modify();C->Modify();Property->SetPropertyValue_InContainer(C,true);
   const TArray<FBox> NoNewBounds;C->OnChanged(NoNewBounds,EChangeType::StateChange);
   B->MarkPackageDirty();return sol::make_object(L,Info(L,C));
  }
  FOptions V;if(!Options(O,C,T,V,E)||!ValidateBody(B,E))return Fail(L,S,E);
  if(V.MaxZ==Distance(C)&&V.Priority==C->GetPriority()&&V.Layer==C->GetPriorityLayer()&&V.Disabled==C->GetIsDisabledFlag())return sol::make_object(L,Info(L,C));
  if(!Editable(B,T,S))return sol::make_object(L,sol::lua_nil);
  TArray<FBox> Bounds=C->ComputeBounds();FScopedTransaction Tx(NSLOCTEXT("NeoStack","ConfigureWaterTerrain","Configure Water Terrain modifier"));
  B->Modify();C->Modify();C->SetIgnoreChanged(true);Apply(C,V);C->SetIgnoreChanged(false);Bounds.Append(C->ComputeBounds());C->OnChanged(Bounds,EChangeType::StateChange);Notify(T,Bounds);B->MarkPackageDirty();return sol::make_object(L,Info(L,C));
 });
 L.set_function("water_terrain_detach",[&L,&S](std::string P)->sol::object
 {
  auto* C=Modifier(P);auto* B=C?Cast<AWaterBody>(C->GetOwner()):nullptr;auto* T=C?C->GetAffectedMeshPartition():nullptr;
  if(!C||!B||!IsValid(T)||!B->GetInstanceComponents().Contains(C)||C==B->GetRootComponent())return Fail(L,S,TEXT("Expected non-root instanced water terrain component"));
  if(!Editable(B,T,S))return sol::make_object(L,sol::lua_nil);
  TArray<FBox> Bounds=C->ComputeBounds();FScopedTransaction Tx(NSLOCTEXT("NeoStack","DetachWaterTerrain","Detach Water Terrain modifier"));
  B->Modify();C->Modify();if(C->GetAttachParent())C->GetAttachParent()->Modify();C->DestroyComponent();Notify(T,Bounds);B->MarkPackageDirty();
  if(B->GetInstanceComponents().Contains(C)||C->IsRegistered())return Fail(L,S,TEXT("Native component removal incomplete; Undo retained"));
  return sol::make_object(L,true);
 });
}
}
#endif
