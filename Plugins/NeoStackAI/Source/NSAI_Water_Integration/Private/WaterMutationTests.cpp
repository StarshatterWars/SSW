#ifndef WITH_NSAI_WATER_INTEGRATION
#define WITH_NSAI_WATER_INTEGRATION 0
#endif
#if WITH_NSAI_WATER_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
#include "WaterExtensionBinding.h"
#include "WaterInfoReadback.h"
#include "WaterBodyRiverActor.h"
#include "WaterBodyLakeActor.h"
#include "WaterBodyComponent.h"
#include "WaterSplineComponent.h"
#include "WaterSplineMetadata.h"
#include "WaterZoneActor.h"
#include "WaterTerrainComponent.h"
#include "WaterSubsystem.h"
#include "Components/BoxComponent.h"
#include "WaterBodyWeightmapSettings.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Engine/Level.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterMutationAtomicityTest,"NeoStack.Water.MutationAtomicityAndUndo",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FWaterMutationAtomicityTest::RunTest(const FString& Parameters)
{
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Not exercised: requires isolated fixture flag"));return true;}
 auto* W=GEditor&&!GEditor->PlayWorld?GEditor->GetEditorWorldContext().World():nullptr;if(!W)return false;
 TSet<TWeakObjectPtr<AActor>> Before;for(TActorIterator<AActor> It(W);It;++It)Before.Add(*It);
 auto* LevelPackage=W->PersistentLevel->GetPackage();const bool LevelDirty=LevelPackage->IsDirty();
 FActorSpawnParameters Spawn;Spawn.ObjectFlags=RF_Transactional;Spawn.OverrideLevel=W->PersistentLevel;Spawn.bDeferConstruction=true;
 auto* River=W->SpawnActor<AWaterBodyRiver>(AWaterBodyRiver::StaticClass(),FTransform::Identity,Spawn);
 if(!TestNotNull(TEXT("native river fixture"),River))return false;
 ON_SCOPE_EXIT{
  TArray<AActor*> Cleanup;for(TActorIterator<AActor> It(W);It;++It)if(!Before.Contains(*It)&&(It->IsA<AWaterBody>()||It->IsA<AWaterZone>()))Cleanup.Add(*It);
  for(auto* A:Cleanup){auto* P=A->GetPackage();W->EditorDestroyActor(A,true);if(P!=LevelPackage)P->SetDirtyFlag(false);}LevelPackage->SetDirtyFlag(LevelDirty);
 };
 auto* Comp=River->GetWaterBodyComponent();if(!TestNotNull(TEXT("river component"),Comp))return false;Comp->bAffectsLandscape=false;
 River->FinishSpawning(FTransform::Identity);auto* Spline=River->GetWaterSpline();auto* Meta=River->GetWaterSplineMetadata();if(!Spline||!Meta)return false;
 Spline->ResetSpline({FVector(0,0,0),FVector(5000,0,0),FVector(10000,2000,0)});
 Spline->SetRelativeLocation(FVector(40,60,0));
 TArray<uint32> EventTypes;
 const FDelegateHandle EventHandle=Spline->OnWaterSplineDataChanged().AddLambda([&](const FOnWaterSplineDataChangedParams& Event){EventTypes.Add(static_cast<uint32>(Event.PropertyChangedEvent.ChangeType));});
 ON_SCOPE_EXIT{Spline->OnWaterSplineDataChanged().Remove(EventHandle);};
 sol::state Lua;Lua.open_libraries(sol::lib::base,sol::lib::math);FLuaSessionData Session;NSAIWaterExtension::BindWaterLua(Lua,Session);Lua["river"]=TCHAR_TO_UTF8(*River->GetPathName());
 int32 Stage=0;auto Run=[&](const char* Code){++Stage;auto Result=Lua.safe_script(Code,sol::script_pass_on_error);if(!Result.valid()){sol::error E=Result;AddError(FString::Printf(TEXT("Water stage%d: %s"),Stage,UTF8_TO_TCHAR(E.what())));for(const auto& Trace:Session.Trace)AddError(Trace);return false;}return true;};
 Lua["river_name"]=TCHAR_TO_UTF8(*River->GetName());Lua["river_label"]=TCHAR_TO_UTF8(*River->GetActorLabel());Lua["component_path"]=TCHAR_TO_UTF8(*Comp->GetPathName());
 // Positive resolution and a valid mutation must pass before rejected requests
 // can count as atomicity coverage; lookup failure must never be a false pass.
 if(!Run("local points=assert(water_river_get_points(river));assert(#points==3);assert(#assert(water_river_get_points(river_name))==3);assert(#assert(water_river_get_points(river_label))==3);assert(water_river_set_point(river,1,{width=points[1].width}));assert(water_river_get_points(component_path)==nil);assert(water_river_get_points(river..'_missing')==nil)"))return false;
 auto* Package=River->GetPackage();const int32 Count=Spline->GetNumberOfSplinePoints();const FVector Position=Spline->GetLocationAtSplinePoint(0,ESplineCoordinateSpace::World);const float Width=Meta->RiverWidth.Points[0].OutVal;
 Package->SetDirtyFlag(false);
 if(!Run("assert(water_river_set_point(river,1,{location={x=999},width=0/0})==false);assert(water_river_add_point(river,{x=12000},800,200,math.huge)==nil)"))return false;
 TestEqual(TEXT("invalid river edits retain count"),Spline->GetNumberOfSplinePoints(),Count);TestEqual(TEXT("invalid mixed edit retains position"),Spline->GetLocationAtSplinePoint(0,ESplineCoordinateSpace::World),Position);TestEqual(TEXT("invalid mixed edit retains width"),Meta->RiverWidth.Points[0].OutVal,Width);TestFalse(TEXT("invalid river edits do not dirty"),Package->IsDirty());
 TestEqual(TEXT("rejected/no-op edits publish no event"),EventTypes.Num(),0);
 if(!Run("assert(water_river_set_point(river,1,{location={x=100,y=200,z=30},width=777,depth=222,velocity=-5,audio=.25}))"))return false;
 if(!TestEqual(TEXT("set point publishes exactly one final event"),EventTypes.Num(),1))return false;
 TestEqual(TEXT("set point uses ValueSet instead of ignored Interactive"),EventTypes.Last(),uint32(EPropertyChangeType::ValueSet));
 TestEqual(TEXT("river width committed"),Meta->RiverWidth.Points[0].OutVal,777.f);
 if(!TestTrue(TEXT("Undo river point"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo point position"),Spline->GetLocationAtSplinePoint(0,ESplineCoordinateSpace::World),Position);TestEqual(TEXT("Undo point width"),Meta->RiverWidth.Points[0].OutVal,Width);
 EventTypes.Reset();
 if(!Run("assert(water_river_add_point(river,{x=15000,y=3000,z=0},888,333,-8,.4))"))return false;
 if(!TestEqual(TEXT("add point publishes exactly one final event"),EventTypes.Num(),1))return false;
 TestEqual(TEXT("add point uses ValueSet"),EventTypes.Last(),uint32(EPropertyChangeType::ValueSet));
 TestEqual(TEXT("new metadata width"),Meta->RiverWidth.Points.Last().OutVal,888.f);
 TestTrue(TEXT("add uses spline component world transform with relative offset"),Spline->GetLocationAtSplinePoint(Count,ESplineCoordinateSpace::World).Equals(FVector(15000,3000,0),1e-6));
 if(!TestTrue(TEXT("Undo add point"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo add spline count"),Spline->GetNumberOfSplinePoints(),Count);TestEqual(TEXT("Undo add metadata count"),Meta->RiverWidth.Points.Num(),Count);
 if(!TestTrue(TEXT("Redo add point"),GEditor->RedoTransaction()))return false;
 TestEqual(TEXT("Redo added metadata value"),Meta->RiverWidth.Points.Last().OutVal,888.f);
 const float ChannelDepth=Comp->CurveSettings.ChannelDepth;const bool Affects=Comp->bAffectsLandscape;Package->SetDirtyFlag(false);
 if(!Run("assert(water_set_landscape(river,{affects_landscape=true,channel_depth=1e300})==false);assert(water_set_landscape(river,{channel_depth=99,landscape_layer_position='bad'})==false)"))return false;
 TestEqual(TEXT("invalid landscape keeps flag"),Comp->bAffectsLandscape,Affects);TestEqual(TEXT("invalid landscape keeps depth"),Comp->CurveSettings.ChannelDepth,ChannelDepth);TestFalse(TEXT("invalid landscape clean"),Package->IsDirty());
 if(!Run("assert(water_set_landscape(river,{channel_depth=345,shape_dilation=12}))"))return false;
 TestEqual(TEXT("landscape depth committed"),Comp->CurveSettings.ChannelDepth,345.f);if(!TestTrue(TEXT("Undo landscape settings"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("Undo landscape depth"),Comp->CurveSettings.ChannelDepth,ChannelDepth);
 const auto OriginalHM=Comp->WaterHeightmapSettings;Package->SetDirtyFlag(false);
 if(!Run("assert(water_set_brush_effects(river,{edge_offset=123,terracing={spacing=math.huge}})==false);assert(water_set_brush_effects(river,{z_offset=55,blurring={radius=1.5}})==false)"))return false;
 TestTrue(TEXT("invalid nested brush leaves all fields"),FWaterBodyHeightmapSettings::StaticStruct()->CompareScriptStruct(&OriginalHM,&Comp->WaterHeightmapSettings,0));TestFalse(TEXT("invalid brush clean"),Package->IsDirty());
 if(!Run("assert(water_set_brush_effects(river,{edge_offset=-55,displacement={height=-12,midpoint=-128},blurring={radius=3,enabled=false}}))"))return false;
 if(!TestTrue(TEXT("Undo brush settings"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo every brush field"),FWaterBodyHeightmapSettings::StaticStruct()->CompareScriptStruct(&OriginalHM,&Comp->WaterHeightmapSettings,0));
 if(!Run("assert(water_set_landscape_painting(river,{layers={Original={falloff_width=200}}}))"))return false;
 Package->SetDirtyFlag(false);
 if(!Run("assert(water_set_landscape_painting(river,{layers={Valid={opacity=.5},Invalid={texture_tiling=1e300}}})==false)"))return false;
 TestTrue(TEXT("failed map replacement keeps original"),Comp->LayerWeightmapSettings.Contains(FName(TEXT("Original"))));TestEqual(TEXT("failed map replacement retains count"),Comp->LayerWeightmapSettings.Num(),1);TestFalse(TEXT("invalid painting clean"),Package->IsDirty());
 if(!Run("assert(water_set_landscape_painting(river,{layers={Replacement={falloff_width=512,opacity=.5}}}))"))return false;
 if(!TestTrue(TEXT("Undo painting replacement"),GEditor->UndoTransaction()))return false;TestTrue(TEXT("Undo restores prior named painting layer"),Comp->LayerWeightmapSettings.Contains(FName(TEXT("Original"))));
 Package->SetDirtyFlag(false);if(!Run("assert(water_set_landscape_painting(river,{layers={Original={falloff_width=200}}}));assert(water_set_brush_effects(river,{}));assert(water_river_set_point(river,1,{}));assert(water_set_landscape(river,{}))"))return false;TestFalse(TEXT("no-op updates remain clean"),Package->IsDirty());
 // Exercise the protected properties through reflection only for independent
 // readback; the binding must stage them together with ordinary component fields.
 auto* PriorityProp=FindFProperty<FIntProperty>(Comp->GetClass(),TEXT("OverlapMaterialPriority"));
 auto* DepthProp=FindFProperty<FNumericProperty>(Comp->GetClass(),TEXT("FixedWaterDepth"));
 if(!TestNotNull(TEXT("native overlap priority property"),PriorityProp)||!TestNotNull(TEXT("native fixed depth property"),DepthProp))return false;
 auto ReadPriority=[&](){return PriorityProp->GetPropertyValue_InContainer(Comp);};
 auto ReadDepth=[&](){return DepthProp->GetFloatingPointPropertyValue(DepthProp->ContainerPtrToValuePtr<void>(Comp));};
 const int32 PriorPriority=ReadPriority();const double PriorDepth=ReadDepth();const float PriorMask=Comp->TargetWaveMaskDepth;const bool PriorOverlap=Comp->GetGenerateOverlapEvents();
 Lua["prior_mask"]=PriorMask;Lua["new_overlap"]=!PriorOverlap;
 Package->SetDirtyFlag(false);
 if(!Run("assert(water_configure_body(river,{target_wave_mask_depth=prior_mask}));assert(water_configure_body(river,{overlap_material_priority=77,target_wave_mask_depth=-1})==false);assert(water_configure_body(river,{overlap_material_priority=77,target_wave_mask_depth=123,fixed_water_depth=math.huge})==false);assert(water_configure_body(river,{fixed_water_depth=123,generate_overlap_events='bad'})==false);assert(water_configure_body(river,{shape_dilation=123,overlap_material_priority=1.5})==false);assert(water_configure_body(river,{})==false)"))return false;
 TestEqual(TEXT("invalid configure retains priority"),ReadPriority(),PriorPriority);TestEqual(TEXT("invalid configure retains fixed depth"),ReadDepth(),PriorDepth);TestEqual(TEXT("invalid configure retains wave mask"),Comp->TargetWaveMaskDepth,PriorMask);TestFalse(TEXT("invalid and no-op configure stay clean"),Package->IsDirty());
 if(!Run("assert(water_configure_body(river,{overlap_material_priority=9000,fixed_water_depth=432.125,target_wave_mask_depth=123,generate_overlap_events=new_overlap}))"))return false;
 TestEqual(TEXT("configure preserves native priority clamp"),ReadPriority(),8191);TestEqual(TEXT("configure fixed depth committed"),ReadDepth(),432.125);TestEqual(TEXT("configure wave mask committed"),Comp->TargetWaveMaskDepth,123.f);TestEqual(TEXT("configure overlap setter committed"),Comp->GetGenerateOverlapEvents(),!PriorOverlap);
 if(!TestTrue(TEXT("Undo body configuration"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo restores protected priority"),ReadPriority(),PriorPriority);TestEqual(TEXT("Undo restores protected fixed depth"),ReadDepth(),PriorDepth);TestEqual(TEXT("Undo restores wave mask"),Comp->TargetWaveMaskDepth,PriorMask);TestEqual(TEXT("Undo restores overlap events"),Comp->GetGenerateOverlapEvents(),PriorOverlap);
 if(!TestTrue(TEXT("Redo body configuration"),GEditor->RedoTransaction()))return false;
 TestEqual(TEXT("Redo restores fixed depth"),ReadDepth(),432.125);TestEqual(TEXT("Redo restores priority"),ReadPriority(),8191);
 Package->SetDirtyFlag(false);if(!Run("assert(water_configure_body(river,{overlap_material_priority=9000,fixed_water_depth=432.125,target_wave_mask_depth=123,generate_overlap_events=new_overlap}))"))return false;TestFalse(TEXT("identical protected configuration stays clean"),Package->IsDirty());
 // Native PostEditUndo reruns UpdateWaterHeight and cannot restore nonplanar
 // flat-water input. Prove all settings paths refuse it without any mutation,
 // then verify ordinary Undo on a valid planar fixture.
 auto* Lake=W->SpawnActor<AWaterBodyLake>(AWaterBodyLake::StaticClass(),FTransform::Identity,Spawn);
 if(!TestNotNull(TEXT("native lake fixture"),Lake))return false;
 auto* LakeComp=Lake->GetWaterBodyComponent();LakeComp->bAffectsLandscape=false;Lake->FinishSpawning(FTransform::Identity);
 auto* LakeSpline=Lake->GetWaterSpline();if(!TestNotNull(TEXT("lake spline"),LakeSpline))return false;
 LakeSpline->ResetSpline({FVector(0,0,0),FVector(600,0,0),FVector(600,600,0),FVector(0,600,0)});LakeSpline->SetClosedLoop(true);
 LakeSpline->SetLocationAtSplinePoint(1,FVector(600,0,123),ESplineCoordinateSpace::World,false);LakeSpline->SetLocationAtSplinePoint(2,FVector(600,600,-75),ESplineCoordinateSpace::World,false);LakeSpline->UpdateSpline();
 TArray<FVector> LakePositions;for(int32 I=0;I<LakeSpline->GetNumberOfSplinePoints();++I)LakePositions.Add(LakeSpline->GetLocationAtSplinePoint(I,ESplineCoordinateSpace::World));
 TestEqual(TEXT("nonplanar lake setup before mutation"),LakePositions[1].Z,123.0);
 Lua["lake"]=TCHAR_TO_UTF8(*Lake->GetPathName());
 const auto LakeHM=LakeComp->WaterHeightmapSettings;const float LakeDepth=LakeComp->CurveSettings.ChannelDepth;
 auto* LakePackage=Lake->GetPackage();LakePackage->SetDirtyFlag(false);
 if(!Run("assert(water_configure_body(lake,{target_wave_mask_depth=987})==false);assert(water_set_brush_effects(lake,{z_offset=2})==false);assert(water_set_landscape(lake,{channel_depth=987})==false);assert(water_set_landscape_painting(lake,{layers={Proof={falloff_width=200}}})==false)"))return false;
 for(int32 I=0;I<LakePositions.Num();++I)TestTrue(TEXT("refusal preserves every nonplanar point"),LakeSpline->GetLocationAtSplinePoint(I,ESplineCoordinateSpace::World).Equals(LakePositions[I],1e-6));
 TestTrue(TEXT("refusal preserves lake brush settings"),FWaterBodyHeightmapSettings::StaticStruct()->CompareScriptStruct(&LakeHM,&LakeComp->WaterHeightmapSettings,0));TestEqual(TEXT("refusal preserves lake depth"),LakeComp->CurveSettings.ChannelDepth,LakeDepth);TestFalse(TEXT("refusal creates no painting layer"),LakeComp->LayerWeightmapSettings.Contains(FName(TEXT("Proof"))));TestFalse(TEXT("refusal leaves lake package clean"),LakePackage->IsDirty());
 // Explicit fixture-only repair, separate from the binding under test.
 for(int32 I=0;I<LakePositions.Num();++I){LakePositions[I].Z=static_cast<float>(Lake->GetActorLocation().Z);LakeSpline->SetLocationAtSplinePoint(I,LakePositions[I],ESplineCoordinateSpace::World,false);}LakeSpline->UpdateSpline();
 if(!Run("assert(water_set_brush_effects(lake,{z_offset=2}))"))return false;
 TestEqual(TEXT("valid planar lake setting committed"),LakeComp->WaterHeightmapSettings.FalloffSettings.ZOffset,2.f);
 if(!TestTrue(TEXT("Undo valid planar lake settings"),GEditor->UndoTransaction()))return false;
 TestTrue(TEXT("Undo restores lake settings"),FWaterBodyHeightmapSettings::StaticStruct()->CompareScriptStruct(&LakeHM,&LakeComp->WaterHeightmapSettings,0));
 for(int32 I=0;I<LakePositions.Num();++I)TestTrue(TEXT("Undo preserves valid planar lake points"),LakeSpline->GetLocationAtSplinePoint(I,ESplineCoordinateSpace::World).Equals(LakePositions[I],1e-6));
 if(!TestTrue(TEXT("Redo valid planar lake settings"),GEditor->RedoTransaction()))return false;
 TestEqual(TEXT("Redo restores planar lake setting"),LakeComp->WaterHeightmapSettings.FalloffSettings.ZOffset,2.f);
 const float LakeMask=LakeComp->TargetWaveMaskDepth;
 if(!Run("assert(water_configure_body(lake,{target_wave_mask_depth=987}))"))return false;
 TestEqual(TEXT("planar lake body configuration committed"),LakeComp->TargetWaveMaskDepth,987.f);
 if(!TestTrue(TEXT("Undo planar lake body configuration"),GEditor->UndoTransaction()))return false;
 TestEqual(TEXT("Undo planar lake wave mask"),LakeComp->TargetWaveMaskDepth,LakeMask);
 for(int32 I=0;I<LakePositions.Num();++I)TestTrue(TEXT("body configuration Undo preserves planar points"),LakeSpline->GetLocationAtSplinePoint(I,ESplineCoordinateSpace::World).Equals(LakePositions[I],1e-6));
 // Opt-in diagnostics inspect the native registry, never reflected actor guesses.
 auto* Marker=NewObject<UWaterTerrainComponent>(River,NAME_None,RF_Transactional);
 auto* Primitive=NewObject<UBoxComponent>(River,NAME_None,RF_Transactional);
 River->AddInstanceComponent(Primitive);Primitive->SetBoxExtent(FVector(100));Primitive->RegisterComponent();
 River->AddInstanceComponent(Marker);Marker->RegisterComponent();
 // Native registry is a multimap: two markers on one owned fixture are valid.
 auto* SecondMarker=NewObject<UWaterTerrainComponent>(River,NAME_None,RF_Transactional);River->AddInstanceComponent(SecondMarker);SecondMarker->RegisterComponent();
 ON_SCOPE_EXIT{SecondMarker->DestroyComponent();Marker->DestroyComponent();Primitive->DestroyComponent();};
 auto* DiagnosticZone=W->SpawnActor<AWaterZone>();if(!TestNotNull(TEXT("diagnostic zone fixture"),DiagnosticZone))return false;
 DiagnosticZone->SetActorLocation(FVector::ZeroVector);DiagnosticZone->SetZoneExtent(FVector2D(100000,100000));
 TestTrue(TEXT("native marker affects fixture zone"),Marker->AffectsWaterZone(DiagnosticZone));
 auto* WaterSub=UWaterSubsystem::GetWaterSubsystem(W);if(!TestNotNull(TEXT("water subsystem fixture"),WaterSub))return false;
 TArray<UWaterTerrainComponent*> Registry;WaterSub->GetWaterTerrainComponents(Registry);TestTrue(TEXT("native registry contains marker"),Registry.Contains(Marker));TestTrue(TEXT("native registry contains second same-owner marker"),Registry.Contains(SecondMarker));
 Lua["marker_path"]=TCHAR_TO_UTF8(*Marker->GetPathName());Lua["primitive_path"]=TCHAR_TO_UTF8(*Primitive->GetPathName());Lua["zone_path"]=TCHAR_TO_UTF8(*DiagnosticZone->GetPathName());
 auto* DiagnosticZonePackage=DiagnosticZone->GetPackage();Package->SetDirtyFlag(false);const bool DiagnosticZoneDirty=DiagnosticZonePackage->IsDirty();
 if(!Run("local d=assert(water_subsystem_info());assert(d.world=='editor' and d.terrain_components==nil and d.zones==nil);assert(water_subsystem_info({world='pie'})==nil);assert(water_subsystem_info({world='game'})==nil);assert(water_subsystem_info({limit=0})==nil);assert(water_subsystem_info({limit=65})==nil);assert(water_subsystem_info({limit=1.5})==nil);assert(water_subsystem_info({limit=0/0})==nil);assert(water_subsystem_info({terrain_diagnostics='yes'})==nil);assert(water_subsystem_info({unknown=true})==nil);assert(water_subsystem_info(5)==nil)"))return false;
 if(!Run("local d=assert(water_subsystem_info({terrain_diagnostics=true,limit=64}));assert(d.returned_component_count==#d.terrain_components and d.returned_zone_count==#d.zones);local found;local previous='';for _,r in ipairs(d.terrain_components) do assert(r.component_path>previous);previous=r.component_path;if r.component_path==marker_path then found=r end end;assert(found and found.is_registered);local primitive=false;for _,p in ipairs(found.primitive_paths) do if p==primitive_path then primitive=true end end;assert(primitive);if found.zone_associations_complete then local zone=false;for _,p in ipairs(found.affected_zone_paths) do if p==zone_path then zone=true end end;assert(zone) end;local capped=assert(water_subsystem_info({terrain_diagnostics=true,limit=1}));assert(capped.eligible_component_count>=2 and #capped.terrain_components==1 and capped.components_truncated);assert(capped.terrain_components[1].component_path==d.terrain_components[1].component_path)"))return false;
 TestFalse(TEXT("diagnostic reads do not dirty marker package"),Package->IsDirty());TestEqual(TEXT("diagnostic reads preserve zone dirty state"),DiagnosticZonePackage->IsDirty(),DiagnosticZoneDirty);
 Marker->UnregisterComponent();WaterSub->GetWaterTerrainComponents(Registry);TestFalse(TEXT("unregistered marker leaves native registry"),Registry.Contains(Marker));TestTrue(TEXT("unregister preserves other same-owner marker"),Registry.Contains(SecondMarker));
 if(!Run("local d=assert(water_subsystem_info({terrain_diagnostics=true,limit=64}));for _,r in ipairs(d.terrain_components) do assert(r.component_path~=marker_path) end"))return false;

 return NSAIWaterInfo::TestReadback(*this);
}
#endif
