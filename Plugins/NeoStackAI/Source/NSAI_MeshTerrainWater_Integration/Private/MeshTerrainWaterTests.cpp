#if WITH_NSAI_MESHTERRAINWATER_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "MeshTerrainWaterBinding.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionWaterModifier.h"
#include "WaterBodyLakeActor.h"
#include "WaterBodyRiverActor.h"
#include "WaterBodyComponent.h"
#include "WaterSplineComponent.h"
#include "WaterSplineMetadata.h"
#include "WaterBrushActorInterface.h"
#include "ScopedTransaction.h"
#include "ActorFactories/ActorFactory.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include <limits>
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshTerrainWaterLifecycleTest,"NeoStack.MeshTerrain.WaterAttachmentLifecycle",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMeshTerrainWaterLifecycleTest::RunTest(const FString& Parameters)
{
 using namespace UE::MeshPartition;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: requires dedicated WP fixture opt-in"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;
 if(!W||!W->GetWorldPartition()||GEditor->PlayWorld||!GEditor->Trans){AddError(TEXT("Requires active WP editor outside PIE"));return false;}
 TSet<AActor*> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 UPackage* LevelPackage=W->PersistentLevel->GetPackage();const bool WasDirty=LevelPackage->IsDirty();
 ON_SCOPE_EXIT
 {
  NSAIMeshTerrainWater::SetAttachFailureForTest(false);
  TArray<AActor*> Bodies,Terrains,Others;
  for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)){if(It->IsA<AWaterBody>())Bodies.Add(*It);else if(It->IsA<AMeshPartition>())Terrains.Add(*It);else Others.Add(*It);}
  Bodies.Append(Terrains);Bodies.Append(Others);
  for(AActor* A:Bodies){UPackage* P=A->GetPackage();W->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}
  LevelPackage->SetDirtyFlag(WasDirty);
 };
 FActorSpawnParameters Params;Params.ObjectFlags=RF_Transactional;Params.OverrideLevel=W->PersistentLevel;
 auto* Terrain=W->SpawnActor<AMeshPartition>(Params);
 if(!TestNotNull(TEXT("terrain fixture"),Terrain))return false;
 auto* Editor=NewObject<UMeshPartitionEditorComponent>(Terrain,NAME_None,RF_Transactional);Terrain->AddInstanceComponent(Editor);Terrain->SetMeshPartitionComponent(Editor);
 auto* Definition=DuplicateObject<UMeshPartitionDefinition>(UMeshPartitionDefinition::GetDefaultMegaMeshDefinition(),Terrain);
 Terrain->SetMeshPartitionDefinition(Definition);
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::math);FLuaSessionData Session;NSAIMeshTerrainWater::BindLua(Lua,Session);
 Lua["terrain_path"]=TCHAR_TO_UTF8(*Terrain->GetPathName());
 auto Run=[&](const char* Script){auto R=Lua.safe_script(Script,sol::script_pass_on_error);if(!R.valid()){sol::error E=R;AddError(UTF8_TO_TCHAR(E.what()));for(const FString& Line:Session.Trace)AddInfo(Line);return false;}return true;};
 for(UClass* Type:{AWaterBodyLake::StaticClass(),AWaterBodyRiver::StaticClass()})
 {
  UActorFactory* Factory=GEditor->FindActorFactoryForActorClass(Type);if(!TestNotNull(TEXT("native water actor factory"),Factory))return false;
  auto* B=Cast<AWaterBody>(Factory->CreateActor(Type,W->PersistentLevel,FTransform::Identity));if(!TestNotNull(TEXT("native body"),B))return false;
  auto* Component=B->GetWaterBodyComponent();auto* Spline=Component?Component->GetWaterSpline():nullptr;
  if(!TestNotNull(TEXT("water spline"),Spline))return false;
  Component->WaterHeightmapSettings.FalloffSettings.FalloffMode=EWaterBrushFalloffMode::Width;
  Component->WaterHeightmapSettings.FalloffSettings.FalloffWidth=200;Component->CurveSettings.CurveRampWidth=200;
  FString Error;if(!TestTrue(TEXT("native default body validates"),NSAIMeshTerrainWater::ValidateBody(B,Error))){AddError(Error);return false;}
  if(Type==AWaterBodyLake::StaticClass()){Spline->SetClosedLoop(false);TestFalse(TEXT("open lake refused before native ensure"),NSAIMeshTerrainWater::ValidateBody(B,Error));Spline->SetClosedLoop(true);}
  else
  {
   auto* Metadata=Component->GetWaterSplineMetadata();float Width=Metadata->RiverWidth.Points[0].OutVal;
   Metadata->RiverWidth.Points[0].OutVal=std::numeric_limits<float>::quiet_NaN();TestFalse(TEXT("nonfinite river width refused"),NSAIMeshTerrainWater::ValidateBody(B,Error));Metadata->RiverWidth.Points[0].OutVal=Width;
  }
  Lua["body_path"]=TCHAR_TO_UTF8(*B->GetPathName());B->GetPackage()->SetDirtyFlag(false);
  if(!Run("assert(water_terrain_attach(body_path,terrain_path,{max_z_distance=0})==nil);assert(water_terrain_attach(body_path,terrain_path,{priority=math.huge})==nil)"))return false;
  TestFalse(TEXT("invalid options keep body clean"),B->GetPackage()->IsDirty());
  Terrain->GetPackage()->SetDirtyFlag(false);NSAIMeshTerrainWater::SetAttachFailureForTest(true);
  if(!Run("assert(water_terrain_attach(body_path,terrain_path)==nil)"))return false;
  NSAIMeshTerrainWater::SetAttachFailureForTest(false);
  TArray<UWaterModifier*> FailedComponents;B->GetComponents<UWaterModifier>(FailedComponents);
  TestEqual(TEXT("failed attachment leaves no component"),FailedComponents.Num(),0);
  TestFalse(TEXT("failed attachment restores body dirty"),B->GetPackage()->IsDirty());
  TestFalse(TEXT("failed attachment restores terrain dirty"),Terrain->GetPackage()->IsDirty());
  if(!Run("attachment=assert(water_terrain_attach(body_path,terrain_path)); id=attachment.id; assert(attachment.registered);assert(water_terrain_attach(body_path,terrain_path).id==id)"))return false;
  const std::string Path=Lua.get<std::string>("id");auto* Original=FindObject<UWaterModifier>(nullptr,UTF8_TO_TCHAR(Path.c_str()));
  if(!TestNotNull(TEXT("reflected concrete modifier"),Original))return false;
  TestEqual(TEXT("modifier owned by water actor"),Original->GetOwner(),static_cast<AActor*>(B));
  if(!TestTrue(TEXT("Undo attachment"),GEditor->UndoTransaction()))return false;
  TArray<UWaterModifier*> Components;B->GetComponents<UWaterModifier>(Components);TestEqual(TEXT("Undo removes component membership"),Components.Num(),0);
  if(!TestTrue(TEXT("Redo attachment"),GEditor->RedoTransaction()))return false;
  auto* Restored=FindObject<UWaterModifier>(nullptr,UTF8_TO_TCHAR(Path.c_str()));TestEqual(TEXT("Redo preserves component identity"),Restored,Original);
  const FGuid EnabledKey=Restored->GetCacheKey();
  {
   FScopedTransaction Tx(NSLOCTEXT("NeoStack","TestWaterBodyDisable","Test Water body disable"));
   Component->Modify();Component->bAffectsLandscape=false;
   IWaterBrushActorInterface::FWaterBrushActorChangedEventParams Event(B);
   B->BroadcastWaterBrushActorChangedEvent(Event);
  }
  TestNotEqual(TEXT("disabled body event invalidates terrain cache"),Restored->GetCacheKey(),EnabledKey);
  if(!TestTrue(TEXT("Undo body disable"),GEditor->UndoTransaction()))return false;
  TestTrue(TEXT("Undo restores body landscape flag"),Component->bAffectsLandscape);
  // Native events also occur without a scoped edit (e.g. programmatic setters).
  Component->bAffectsLandscape=false;
  B->GetPackage()->SetDirtyFlag(false);Terrain->GetPackage()->SetDirtyFlag(false);
  const FGuid BeforeUnscopedEvent=Restored->GetCacheKey();
  IWaterBrushActorInterface::FWaterBrushActorChangedEventParams UnscopedEvent(B);
  B->BroadcastWaterBrushActorChangedEvent(UnscopedEvent);
  TestNotEqual(TEXT("unscoped disabled event refreshes cache"),Restored->GetCacheKey(),BeforeUnscopedEvent);
  TestFalse(TEXT("unscoped event does not dirty water package"),B->GetPackage()->IsDirty());
  TestFalse(TEXT("unscoped event does not dirty terrain package"),Terrain->GetPackage()->IsDirty());
  Component->bAffectsLandscape=true;

  if(Type==AWaterBodyLake::StaticClass())
  {
   Spline->SetClosedLoop(false);
   if(!Run("assert(not water_terrain_info(id).body_valid);assert(water_terrain_configure(id,{disabled=false})==nil);local x=assert(water_terrain_configure(id,{disabled=true}));assert(x.disabled and not x.body_valid)"))return false;
   // Repair geometry before Undo re-enables it; recovery never edits the body shape.
   Spline->SetClosedLoop(true);
   if(!TestTrue(TEXT("Undo recovery disable"),GEditor->UndoTransaction()))return false;
   if(!Run("assert(not water_terrain_info(id).disabled)"))return false;
   if(!TestTrue(TEXT("Redo recovery disable"),GEditor->RedoTransaction()))return false;
   if(!Run("assert(water_terrain_info(id).disabled);assert(not water_terrain_configure(id,{disabled=false}).disabled)"))return false;
  }
  if(!Run("assert(water_terrain_info(id).registered);assert(water_terrain_configure(id,{max_z_distance=2500,priority=17,disabled=true}).disabled)"))return false;
  if(!TestTrue(TEXT("Undo attachment settings"),GEditor->UndoTransaction()))return false;
  if(!Run("local x=assert(water_terrain_info(id));assert(x.max_z_distance==10000 and x.priority==0 and not x.disabled);assert(water_terrain_detach(id))"))return false;
  if(!TestTrue(TEXT("water body survives detach"),IsValid(B)&&!B->IsActorBeingDestroyed()))return false;
  if(!TestTrue(TEXT("Undo detach"),GEditor->UndoTransaction()))return false;
  if(!Run("local x=assert(water_terrain_info(id));assert(x.registered);assert(water_terrain_attach(body_path,terrain_path).id==id)"))return false;
  if(!TestTrue(TEXT("Redo detach"),GEditor->RedoTransaction()))return false;
  Components.Reset();B->GetComponents<UWaterModifier>(Components);TestEqual(TEXT("Redo detach removes only component"),Components.Num(),0);
  TestTrue(TEXT("Redo detach retains body spline"),IsValid(B)&&B->GetWaterBodyComponent()->GetWaterSpline()==Spline);
 }
 return true;
}
#endif
