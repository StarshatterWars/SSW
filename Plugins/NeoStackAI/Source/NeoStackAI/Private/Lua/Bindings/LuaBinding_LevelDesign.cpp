// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaPinHelper.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaSubsystem.h"
#include "Lua/NeoLuaState.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Modules/ModuleManager.h"
#include "Tools/NeoStackToolUtils.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Logging/MessageLog.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/PackageName.h"
#include "Selection.h"
#include "ScopedTransaction.h"
#include "Lua/LuaOwnedTransaction.h"
#include "UObject/UnrealType.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/Package.h"
#include "Containers/Ticker.h"
#include "UnrealEdGlobals.h"

// Actor subsystem
#include "Subsystems/EditorActorSubsystem.h"
#include "LevelEditorSubsystem.h"

// Actor / Components
#include "GameFramework/Actor.h"
#include "GameFramework/Volume.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SplineComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Light.h"
#include "Engine/PointLight.h"
#include "Engine/SpotLight.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"

// Folders & Groups
#include "Folder.h"
#include "EditorActorFolders.h"
#include "Editor/GroupActor.h"
#include "ActorGroupingUtils.h"

// Landscape
#include "Landscape.h"
#include "LandscapeProxy.h"
#include "LandscapeInfo.h"
#include "LandscapeComponent.h"
#include "LandscapeEdit.h"
#include "LandscapeDataAccess.h"
#include "LandscapeLayerInfoObject.h"
#include "PhysicalMaterials/PhysicalMaterial.h"

// Foliage
#include "InstancedFoliage.h"
#include "InstancedFoliageActor.h"
#include "FoliageType.h"
#include "FoliageType_InstancedStaticMesh.h"

// Landscape Import (heightmap/weightmap file import)
#include "LandscapeImportHelper.h"

// Procedural Noise (FractalBrownianMotionNoise)
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
#include "ProceduralNoise.h"
#endif

// Landscape Splines
#include "LandscapeSplinesComponent.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"

// Navigation
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"

// Native volume brush construction. Generic AddActor creates the AVolume shell
// but does not run an actor factory, leaving a zero-sized brush.
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"

// Landscape Edit Layers
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
#include "LandscapeEditLayer.h"
#include "LandscapeEditTypes.h"
#endif

// HLOD / Editor Build
#include "EditorBuildUtils.h"

// Audio Component (for add_component)
#include "Components/AudioComponent.h"

// Level Streaming
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingDynamic.h"
// ULevel::MapBuildData is a TObjectPtr to this; dereferencing it for the
// save-level checkout needs the full type, not the forward declaration.
#include "Engine/MapBuildDataRegistry.h"
#include "EditorLevelUtils.h"

// Level loading / saving
#include "FileHelpers.h"

// Layers
#include "Layers/LayersSubsystem.h"

// World Partition
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/DataLayer/DataLayerManager.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/DataLayer/DataLayerInstanceWithAsset.h"
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/WorldDataLayers.h"
#include "WorldPartition/RuntimeHashSet/RuntimePartition.h"
#include "WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.h"
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.h"
#include "WorldPartition/WorldPartitionRuntimeSpatialHash.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

// Water authoring lives in the NSAI_Water extension (water_river_* functions).

// Geometry Scripting lives in the NSAI_GeometryScripting extension module.

// Collision
#include "Engine/HitResult.h"
#include "CollisionQueryParams.h"

// Asset creation
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/SavePackage.h"

// Math
#include "Math/UnrealMathUtility.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#include "LevelSerializerUtils.h"

// ============================================================================
// Helpers
// ============================================================================

namespace LuaBinding_LevelDesignPrivate
{

// ALandscapeProxy::EditorSetLandscapeMaterial is declared but not DLL-exported by the
// Landscape module, so a plugin cannot link against it. Replicate its (tiny) editor body:
// assign the public LandscapeMaterial UPROPERTY and fire PostEditChangeProperty so the
// landscape rebuilds its material. Mirrors LandscapeBlueprintSupport.cpp in the engine.
void SetLandscapeMaterialChecked(ALandscapeProxy* Landscape, UMaterialInterface* NewMaterial)
{
#if WITH_EDITOR
	if (!Landscape) return;
	Landscape->LandscapeMaterial = NewMaterial;
	if (FProperty* MatProp = Landscape->GetClass()->FindPropertyByName(TEXT("LandscapeMaterial")))
	{
		FPropertyChangedEvent PropertyChangedEvent(MatProp, EPropertyChangeType::ValueSet);
		Landscape->PostEditChangeProperty(PropertyChangedEvent);
	}
#endif
}

UWorld* GetEditorWorld()
{
	if (!GEditor) return nullptr;
	return GEditor->GetEditorWorldContext().World();
}

const TCHAR* GetWorldTypeName(EWorldType::Type WorldType)
{
	switch (WorldType)
	{
	case EWorldType::None: return TEXT("None");
	case EWorldType::Game: return TEXT("Game");
	case EWorldType::Editor: return TEXT("Editor");
	case EWorldType::PIE: return TEXT("PIE");
	case EWorldType::EditorPreview: return TEXT("EditorPreview");
	case EWorldType::GamePreview: return TEXT("GamePreview");
	case EWorldType::GameRPC: return TEXT("GameRPC");
	case EWorldType::Inactive: return TEXT("Inactive");
	default: return TEXT("Unknown");
	}
}

// Thin aliases over the shared actor lookup helpers in Lua/LuaActorResolver.h.
inline AActor* FindActorByLabel(UWorld* World, const FString& Label)
{
	return NeoLuaActor::FindByLabel(World, Label);
}

inline AActor* FindActorByNameOrLabel(UWorld* World, const FString& Id)
{
	return NeoLuaActor::FindByNameOrLabel(World, Id);
}

FVector TableToVector(const sol::table& T)
{
	return FVector(
		T.get_or("x", 0.0),
		T.get_or("y", 0.0),
		T.get_or("z", 0.0)
	);
}

FRotator TableToRotator(const sol::table& T)
{
	return FRotator(
		T.get_or("pitch", 0.0),
		T.get_or("yaw", 0.0),
		T.get_or("roll", 0.0)
	);
}

// Instances use a separate strict parser; foliage retains its existing contract.
bool ParseLevelInstanceTransforms(const sol::object& Value, TArray<FTransform>& Out, FString& Error)
{
 if(!Value.is<sol::table>()){Error=TEXT("transforms must be a dense ordered array");return false;}
 const sol::table Rows=Value.as<sol::table>();int32 Count=0;
 for(const auto& Pair:Rows)
 {
  if(++Count>32768||Pair.first.get_type()!=sol::type::number){Error=TEXT("transforms must contain 1..32768 numeric consecutive keys");return false;}
  const double Key=Pair.first.as<double>();
  if(!FMath::IsFinite(Key)||Key<1||Key>32768||Key!=FMath::FloorToDouble(Key)){Error=TEXT("transform keys must be integers starting at 1");return false;}
 }
 if(!Count){Error=TEXT("transforms must not be empty");return false;}
 auto Number=[&](const sol::table& T,const char* Key,double Default,double Limit,double& Result)
 {
  const sol::object V=T[Key];Result=Default;
  if(!V.valid()||V==sol::lua_nil)return true;
  if(V.get_type()!=sol::type::number)return false;
  Result=V.as<double>();return FMath::IsFinite(Result)&&FMath::Abs(Result)<=Limit;
 };
 Out.Reserve(Count);
 for(int32 I=1;I<=Count;++I)
 {
  const sol::object Row=Rows[I];
  auto Fail=[&](){Error=FString::Printf(TEXT("transform %d: expected location x/y/z within +/-1e8cm, rotation pitch/yaw/roll within +/-1e6 degrees, and nonzero scale magnitude 1e-6..1e4; fields must be numeric and keys recognized"),I);return false;};
  if(!Row.is<sol::table>())return Fail();
  const sol::table T=Row.as<sol::table>();
  for(const auto& KV:T){if(KV.first.get_type()!=sol::type::string)return Fail();const auto K=KV.first.as<std::string>();if(K!="location"&&K!="rotation"&&K!="scale"&&K!="x"&&K!="y"&&K!="z")return Fail();}
  FVector Location=FVector::ZeroVector,Scale=FVector::OneVector;FRotator Rotation=FRotator::ZeroRotator;
  const sol::object L=T["location"],R=T["rotation"],S=T["scale"];
  auto Triple=[&](const sol::object& V,const char* A,const char* B,const char* C,double Default,double Limit,double& X,double& Y,double& Z)
  {
   if(!V.is<sol::table>())return false;const sol::table Q=V.as<sol::table>();
   for(const auto& KV:Q){if(KV.first.get_type()!=sol::type::string)return false;const auto K=KV.first.as<std::string>();if(K!=A&&K!=B&&K!=C)return false;}
   return Number(Q,A,Default,Limit,X)&&Number(Q,B,Default,Limit,Y)&&Number(Q,C,Default,Limit,Z);
  };
  if(L.valid()&&L!=sol::lua_nil)
  {
   for(const char* K:{"x","y","z"}){const sol::object V=T[K];if(V.valid()&&V!=sol::lua_nil)return Fail();}
   if(!Triple(L,"x","y","z",0,1e8,Location.X,Location.Y,Location.Z))return Fail();
  }
  else if(!Number(T,"x",0,1e8,Location.X)||!Number(T,"y",0,1e8,Location.Y)||!Number(T,"z",0,1e8,Location.Z))return Fail();
  if(R.valid()&&R!=sol::lua_nil&&!Triple(R,"pitch","yaw","roll",0,1e6,Rotation.Pitch,Rotation.Yaw,Rotation.Roll))return Fail();
  if(S.valid()&&S!=sol::lua_nil&&!Triple(S,"x","y","z",1,1e4,Scale.X,Scale.Y,Scale.Z))return Fail();
  if(Scale.GetAbsMin()<1e-6)return Fail();
  Out.Emplace(Rotation,Location,Scale);
 }
 return true;
}
#if WITH_DEV_AUTOMATION_TESTS
int32 GLevelInstancesFailureStage=0;
TWeakObjectPtr<UPackage> GLevelInstancesFailedPackage;
#endif
AActor* CreateLevelInstances(UWorld* World,UStaticMesh* Mesh,const TArray<FTransform>& Transforms,const FString& Label,const FString& Folder,FLuaSessionData& Session,FString& Error)
{
 ULevel* Level=World?World->GetCurrentLevel():nullptr;
 if(!World||World->WorldType!=EWorldType::Editor||!Level||!Mesh||Transforms.IsEmpty()){Error=TEXT("editor world, level, mesh and transforms required");return nullptr;}
 UPackage* LevelPackage=Level->GetPackage();
 if(!Session.EnsurePackageEditable(LevelPackage,TEXT("add instanced mesh actor"),true)){Error=TEXT("level package is not editable");return nullptr;}
 const bool WasDirty=LevelPackage->IsDirty(),OwnTransaction=GUndo==nullptr;
 FScopedTransaction Tx(NSLOCTEXT("AIK","LDAddInstances","Level Design: Add Instances"));
 Level->Modify();FActorSpawnParameters Spawn;Spawn.OverrideLevel=Level;Spawn.ObjectFlags|=RF_Transactional;
 AActor* Actor=World->SpawnActor<AActor>(FVector::ZeroVector,FRotator::ZeroRotator,Spawn);
 TWeakObjectPtr<UPackage> ActorPackage=Actor?Actor->GetPackage():nullptr;
 auto Rollback=[&](const TCHAR* Reason)->AActor*
 {
  const FString Survivor=Actor?Actor->GetPathName():FString();
#if WITH_DEV_AUTOMATION_TESTS
  GLevelInstancesFailedPackage=ActorPackage;
#endif
  if(Actor&&!World->EditorDestroyActor(Actor,true)){Error=FString::Printf(TEXT("%s; cleanup failed, actor retained at %s; Undo retained"),Reason,*Survivor);return nullptr;}
  if(OwnTransaction)Tx.Cancel();
  if(UPackage* P=ActorPackage.Get();P&&P!=LevelPackage)P->SetDirtyFlag(false);
  LevelPackage->SetDirtyFlag(WasDirty);Error=Reason;return nullptr;
 };
 if(!Actor)return Rollback(TEXT("actor spawn failed"));
 Actor->Modify();
#if WITH_DEV_AUTOMATION_TESTS
 if(GLevelInstancesFailureStage==1)return Rollback(TEXT("Injected instances failure after actor creation"));
#endif
 auto* HISM=NewObject<UHierarchicalInstancedStaticMeshComponent>(Actor,NAME_None,RF_Transactional);
 if(!HISM)return Rollback(TEXT("instance component allocation failed"));
 HISM->Modify();Actor->SetRootComponent(HISM);Actor->AddInstanceComponent(HISM);
 if(!HISM->SetStaticMesh(Mesh))return Rollback(TEXT("instance static mesh assignment failed"));
 HISM->RegisterComponent();
 if(!HISM->IsRegistered())return Rollback(TEXT("instance component registration failed"));
 HISM->AddInstances(Transforms,false,true);
 if(HISM->GetInstanceCount()!=Transforms.Num())return Rollback(TEXT("native instance count does not match the requested array"));
#if WITH_DEV_AUTOMATION_TESTS
 if(GLevelInstancesFailureStage==2)return Rollback(TEXT("Injected instances failure after instance creation"));
#endif
 if(!Label.IsEmpty())Actor->SetActorLabel(Label);
 if(!Folder.IsEmpty())Actor->SetFolderPath(FName(Folder));
 Actor->MarkPackageDirty();return Actor;
}

FVector2D TableToVector2D(const sol::table& T)
{
	return FVector2D(
		T.get_or("x", 0.0),
		T.get_or("y", 0.0)
	);
}

sol::table VectorToTable(sol::state_view& Lua, const FVector& V)
{
	sol::table T = Lua.create_table();
	T["x"] = V.X;
	T["y"] = V.Y;
	T["z"] = V.Z;
	return T;
}

sol::table RotatorToTable(sol::state_view& Lua, const FRotator& R)
{
	sol::table T = Lua.create_table();
	T["pitch"] = R.Pitch;
	T["yaw"] = R.Yaw;
	T["roll"] = R.Roll;
	return T;
}

sol::table Vector2DToTable(sol::state_view& Lua, const FVector2D& V)
{
	sol::table T = Lua.create_table();
	T["x"] = V.X;
	T["y"] = V.Y;
	return T;
}

bool TryParseSplinePointType(const FString& Value, ESplinePointType::Type& OutType)
{
	if (Value.Equals(TEXT("linear"), ESearchCase::IgnoreCase))
		OutType = ESplinePointType::Linear;
	else if (Value.Equals(TEXT("curve"), ESearchCase::IgnoreCase))
		OutType = ESplinePointType::Curve;
	else if (Value.Equals(TEXT("constant"), ESearchCase::IgnoreCase))
		OutType = ESplinePointType::Constant;
	else if (Value.Equals(TEXT("curve_clamped"), ESearchCase::IgnoreCase)
		|| Value.Equals(TEXT("curveclamped"), ESearchCase::IgnoreCase))
		OutType = ESplinePointType::CurveClamped;
	else if (Value.Equals(TEXT("curve_custom_tangent"), ESearchCase::IgnoreCase)
		|| Value.Equals(TEXT("curvecustomtangent"), ESearchCase::IgnoreCase)
		|| Value.Equals(TEXT("custom"), ESearchCase::IgnoreCase))
		OutType = ESplinePointType::CurveCustomTangent;
	else
		return false;
	return true;
}

const TCHAR* SplinePointTypeName(ESplinePointType::Type Type)
{
	switch (Type)
	{
	case ESplinePointType::Linear: return TEXT("linear");
	case ESplinePointType::Curve: return TEXT("curve");
	case ESplinePointType::Constant: return TEXT("constant");
	case ESplinePointType::CurveClamped: return TEXT("curve_clamped");
	case ESplinePointType::CurveCustomTangent: return TEXT("curve_custom_tangent");
	default: return TEXT("unknown");
	}
}

bool TryParseSplineMeshAxis(const FString& Value, ESplineMeshAxis::Type& OutAxis)
{
	if (Value.Equals(TEXT("x"), ESearchCase::IgnoreCase))
		OutAxis = ESplineMeshAxis::X;
	else if (Value.Equals(TEXT("y"), ESearchCase::IgnoreCase))
		OutAxis = ESplineMeshAxis::Y;
	else if (Value.Equals(TEXT("z"), ESearchCase::IgnoreCase))
		OutAxis = ESplineMeshAxis::Z;
	else
		return false;
	return true;
}

const TCHAR* SplineMeshAxisName(ESplineMeshAxis::Type Axis)
{
	switch (Axis)
	{
	case ESplineMeshAxis::X: return TEXT("x");
	case ESplineMeshAxis::Y: return TEXT("y");
	case ESplineMeshAxis::Z: return TEXT("z");
	default: return TEXT("unknown");
	}
}

FVector2D SplineScaleToMeshScale(const FVector& Scale, ESplineMeshAxis::Type Axis)
{
	switch (Axis)
	{
	case ESplineMeshAxis::X: return FVector2D(Scale.Y, Scale.Z);
	case ESplineMeshAxis::Y: return FVector2D(Scale.X, Scale.Z);
	case ESplineMeshAxis::Z: return FVector2D(Scale.X, Scale.Y);
	default: return FVector2D(1.0, 1.0);
	}
}

USplineComponent* FindSplineComponent(AActor* Actor, const FString& ComponentName)
{
	if (!Actor) return nullptr;
	TInlineComponentArray<USplineComponent*> Splines;
	Actor->GetComponents(Splines);
	if (ComponentName.IsEmpty())
		return Splines.Num() > 0 ? Splines[0] : nullptr;
	for (USplineComponent* Spline : Splines)
	{
		if (Spline && Spline->GetName().Equals(ComponentName, ESearchCase::IgnoreCase))
			return Spline;
	}
	return nullptr;
}

sol::table TransformToTable(sol::state_view& Lua, const FTransform& Transform)
{
	sol::table T = Lua.create_table();
	T["location"] = VectorToTable(Lua, Transform.GetLocation());
	T["rotation"] = RotatorToTable(Lua, Transform.Rotator());
	T["scale"] = VectorToTable(Lua, Transform.GetScale3D());
	return T;
}

sol::table BoxToTable(sol::state_view& Lua, const FBox& Box)
{
	sol::table T = Lua.create_table();
	T["valid"] = Box.IsValid;
	if (Box.IsValid)
	{
		T["min"] = VectorToTable(Lua, Box.Min);
		T["max"] = VectorToTable(Lua, Box.Max);
		T["center"] = VectorToTable(Lua, Box.GetCenter());
		T["extent"] = VectorToTable(Lua, Box.GetExtent());
	}
	return T;
}

const TCHAR* WorldPartitionCellStateName(EWorldPartitionRuntimeCellState State)
{
	switch (State)
	{
	case EWorldPartitionRuntimeCellState::Unloaded: return TEXT("unloaded");
	case EWorldPartitionRuntimeCellState::Loaded: return TEXT("loaded");
	case EWorldPartitionRuntimeCellState::Activated: return TEXT("activated");
	default: return TEXT("unknown");
	}
}

const TCHAR* DataLayerRuntimeStateName(EDataLayerRuntimeState State)
{
	switch (State)
	{
	case EDataLayerRuntimeState::Unloaded: return TEXT("unloaded");
	case EDataLayerRuntimeState::Loaded: return TEXT("loaded");
	case EDataLayerRuntimeState::Activated: return TEXT("activated");
	default: return TEXT("unknown");
	}
}

bool IsEditorMapLifecycleSettled()
{
	bool bSettled =
		GUnrealEd
		&& !GUnrealEd->IsPlaySessionRequestQueued()
		&& !GUnrealEd->IsPlayingSessionInEditor()
		&& GEditor
		&& GEditor->PlayWorld == nullptr;
	if (bSettled && GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE
				|| Context.WorldType == EWorldType::GamePreview)
			{
				bSettled = false;
				break;
			}
		}
	}
	return bSettled;
}

struct FDeferredLevelCreateResult
{
	bool bAttempted = false;
	bool bSuccess = false;
	bool bRestoreRequired = false;
	bool bRestoreAttempted = false;
	bool bRestored = false;
	bool bWorldPartition = false;
	FString AssetPath;
	FString TemplatePath;
	FString PreviousMap;
	FString CreatedPackageName;
	FString CreatedWorldName;
	FString LogMessage;
	TWeakObjectPtr<UWorld> StableWorld;
};

void CreateLevelAtLifecycleBoundary(
	const FString& AssetPath,
	const FString& TemplatePath,
	bool bWorldPartition,
	bool bOpen,
	FDeferredLevelCreateResult& Out)
{
	Out.bAttempted = true;
	Out.bWorldPartition = bWorldPartition;
	Out.AssetPath = AssetPath;
	Out.TemplatePath = TemplatePath;

	UWorld* PreviousWorld = GetEditorWorld();
	FString PreviousMap;
	if (PreviousWorld && PreviousWorld->GetOutermost())
	{
		PreviousMap = PreviousWorld->GetOutermost()->GetName();
	}
	Out.PreviousMap = PreviousMap;
	if (!bOpen
		&& (PreviousMap.IsEmpty()
			|| !FPackageName::IsValidLongPackageName(PreviousMap)
			|| !FPackageName::DoesPackageExist(PreviousMap)))
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\", open=false) -> current map \"%s\" is not persisted and cannot be restored safely"),
			*AssetPath,
			*PreviousMap);
		return;
	}

	UWorld* NewWorld = TemplatePath.IsEmpty()
		? UEditorLoadingAndSavingUtils::NewBlankMap(false)
		: UEditorLoadingAndSavingUtils::NewMapFromTemplate(TemplatePath, false);
	if (!NewWorld)
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\") -> failed to create new map at a settled editor lifecycle boundary"),
			*AssetPath);
		return;
	}
	if (NewWorld == PreviousWorld || GetEditorWorld() != NewWorld)
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\") -> Unreal did not activate a distinct new editor world"),
			*AssetPath);
		return;
	}

	if (bWorldPartition)
	{
		if (AWorldSettings* WorldSettings = NewWorld->GetWorldSettings())
		{
			// WP descriptors require external actors. Actor-folder conversion is separate;
			// its public API rejects existing WP and can reset transaction history.
			NewWorld->PersistentLevel->ConvertAllActorsToPackaging(true);
			UWorldPartition::CreateOrRepairWorldPartition(WorldSettings);
		}
	}
	if (!UEditorLoadingAndSavingUtils::SaveMap(NewWorld, AssetPath))
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\") -> map creation succeeded but SaveMap failed"),
			*AssetPath);
		return;
	}

	Out.CreatedWorldName = NewWorld->GetName();
	Out.CreatedPackageName = NewWorld->GetOutermost()
		? NewWorld->GetOutermost()->GetName()
		: FString();
	if (Out.CreatedPackageName != AssetPath)
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\") -> SaveMap produced package \"%s\""),
			*AssetPath,
			*Out.CreatedPackageName);
		return;
	}

	Out.StableWorld = NewWorld;
	Out.bRestoreRequired = !bOpen && PreviousMap != AssetPath;
	Out.bSuccess = IsValid(NewWorld)
		&& NewWorld->WorldType == EWorldType::Editor
		&& NewWorld->PersistentLevel;
	if (!Out.bSuccess)
	{
		Out.LogMessage = FString::Printf(
			TEXT("[FAIL] create_level(\"%s\") -> replacement world was invalid after save"),
			*AssetPath);
	}
}

#if WITH_EDITOR
bool ResolveRuntimeHashSetMainPartition(
	UWorldPartitionRuntimeHashSet* HashSet,
	FName RequestedGrid,
	FName& OutGrid,
	URuntimePartition*& OutPartition)
{
	OutGrid = NAME_None;
	OutPartition = nullptr;
	if (!HashSet)
	{
		return false;
	}

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
	OutGrid = RequestedGrid.IsNone() ? HashSet->GetDefaultGrid() : RequestedGrid;
	OutPartition = const_cast<URuntimePartition*>(
		HashSet->ResolveRuntimePartition(OutGrid, true));
	return OutPartition != nullptr;
#else
	// UE 5.5 keeps RuntimePartitions and ResolveRuntimePartition private and has
	// no GetDefaultGrid(). The reflected array is the serialized source of truth;
	// its first entry is the default grid used by the engine.
	FArrayProperty* RuntimePartitionsProperty = CastField<FArrayProperty>(
		HashSet->GetClass()->FindPropertyByName(TEXT("RuntimePartitions")));
	if (!RuntimePartitionsProperty)
	{
		return false;
	}
	FScriptArrayHelper RuntimePartitions(
		RuntimePartitionsProperty,
		RuntimePartitionsProperty->ContainerPtrToValuePtr<void>(HashSet));
	for (int32 Index = 0; Index < RuntimePartitions.Num(); ++Index)
	{
		FRuntimePartitionDesc* Desc = reinterpret_cast<FRuntimePartitionDesc*>(
			RuntimePartitions.GetRawPtr(Index));
		if (Desc && ((RequestedGrid.IsNone() && Index == 0)
			|| Desc->Name.IsEqual(RequestedGrid, ENameCase::IgnoreCase)))
		{
			OutGrid = Desc->Name;
			OutPartition = Desc->MainLayer;
			return OutPartition != nullptr;
		}
	}
	return false;
#endif
}

int32 GetRuntimePartitionLHGridCellSize(const URuntimePartitionLHGrid* Grid)
{
	if (!Grid)
	{
		return 0;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
	return static_cast<int32>(Grid->GetCellSize());
#else
	const FNumericProperty* CellSizeProperty = CastField<FNumericProperty>(
		Grid->GetClass()->FindPropertyByName(TEXT("CellSize")));
	if (!CellSizeProperty)
	{
		return 0;
	}
	const void* CellSize = CellSizeProperty->ContainerPtrToValuePtr<void>(Grid);
	return static_cast<int32>(CellSizeProperty->GetUnsignedIntPropertyValue(CellSize));
#endif
}

bool SetDataLayerInitialRuntimeState(
	UDataLayerInstance* Instance,
	EDataLayerRuntimeState State)
{
	if (!Instance)
	{
		return false;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
	Instance->SetInitialRuntimeState(State);
	return true;
#else
	// UE 5.5 exposes InitialRuntimeState as an editable UPROPERTY but has no
	// public setter. Write through the reflected enum and emit the normal editor
	// property notification so the asset follows the native edit lifecycle.
	FEnumProperty* StateProperty = CastField<FEnumProperty>(
		Instance->GetClass()->FindPropertyByName(TEXT("InitialRuntimeState")));
	if (!StateProperty || !StateProperty->GetUnderlyingProperty())
	{
		return false;
	}
	void* StateValue = StateProperty->ContainerPtrToValuePtr<void>(Instance);
	StateProperty->GetUnderlyingProperty()->SetIntPropertyValue(
		StateValue,
		static_cast<int64>(State));
	FPropertyChangedEvent StateChanged(StateProperty, EPropertyChangeType::ValueSet);
	Instance->PostEditChangeProperty(StateChanged);
	return true;
#endif
}
#endif

sol::table WorldPartitionGridInfoToTable(sol::state_view& Lua, UWorldPartition* WorldPartition)
{
	sol::table Result = Lua.create_table();
	sol::table Grids = Lua.create_table();
	int32 GridCount = 0;

	if (!WorldPartition || !WorldPartition->RuntimeHash)
	{
		Result["runtime_hash_class"] = "";
		Result["grid_count"] = 0;
		Result["grids"] = Grids;
		return Result;
	}

	Result["runtime_hash_class"] =
		TCHAR_TO_UTF8(*WorldPartition->RuntimeHash->GetClass()->GetPathName());

#if WITH_EDITOR
	if (UWorldPartitionRuntimeHashSet* HashSet =
		Cast<UWorldPartitionRuntimeHashSet>(WorldPartition->RuntimeHash))
	{
		FName DefaultGridName;
		URuntimePartition* MainPartition = nullptr;
		if (ResolveRuntimeHashSetMainPartition(
			HashSet,
			NAME_None,
			DefaultGridName,
			MainPartition))
		{
			sol::table Entry = Lua.create_table();
			Entry["name"] = TCHAR_TO_UTF8(*DefaultGridName.ToString());
			Entry["class"] = TCHAR_TO_UTF8(*MainPartition->GetClass()->GetPathName());
			Entry["loading_range"] = MainPartition->LoadingRange;
			Entry["block_on_slow_streaming"] = MainPartition->bBlockOnSlowStreaming;
			Entry["priority"] = MainPartition->Priority;
			if (const URuntimePartitionLHGrid* LHGrid =
				Cast<URuntimePartitionLHGrid>(MainPartition))
			{
				Entry["cell_size"] = static_cast<int64>(
					GetRuntimePartitionLHGridCellSize(LHGrid));
			}
			Grids[++GridCount] = Entry;
		}
	}
	else if (UWorldPartitionRuntimeSpatialHash* SpatialHash =
		Cast<UWorldPartitionRuntimeSpatialHash>(WorldPartition->RuntimeHash))
	{
		if (FArrayProperty* GridsArrayProp = CastField<FArrayProperty>(
			SpatialHash->GetClass()->FindPropertyByName(TEXT("Grids"))))
		{
			FScriptArrayHelper ArrayHelper(
				GridsArrayProp,
				GridsArrayProp->ContainerPtrToValuePtr<void>(SpatialHash));
			for (int32 GridIndex = 0; GridIndex < ArrayHelper.Num(); ++GridIndex)
			{
				const FSpatialHashRuntimeGrid* Grid =
					reinterpret_cast<const FSpatialHashRuntimeGrid*>(
						ArrayHelper.GetRawPtr(GridIndex));
				if (!Grid)
				{
					continue;
				}
				sol::table Entry = Lua.create_table();
				Entry["name"] = TCHAR_TO_UTF8(*Grid->GridName.ToString());
				Entry["class"] = "WorldPartitionRuntimeSpatialHash";
				Entry["cell_size"] = Grid->CellSize;
				Entry["loading_range"] = Grid->LoadingRange;
				Entry["block_on_slow_streaming"] = Grid->bBlockOnSlowStreaming;
				Entry["priority"] = Grid->Priority;
				Grids[++GridCount] = Entry;
			}
		}
	}
#endif

	Result["grid_count"] = GridCount;
	Result["grids"] = Grids;
	return Result;
}

bool TryParseActorMobility(const FString& Value, EComponentMobility::Type& OutMobility)
{
	if (Value.Equals(TEXT("static"), ESearchCase::IgnoreCase))
	{
		OutMobility = EComponentMobility::Static;
		return true;
	}
	if (Value.Equals(TEXT("stationary"), ESearchCase::IgnoreCase))
	{
		OutMobility = EComponentMobility::Stationary;
		return true;
	}
	if (Value.Equals(TEXT("movable"), ESearchCase::IgnoreCase))
	{
		OutMobility = EComponentMobility::Movable;
		return true;
	}
	return false;
}

sol::table ActorToTable(sol::state_view& Lua, AActor* Actor)
{
	sol::table T = Lua.create_table();
	T["name"] = TCHAR_TO_UTF8(*Actor->GetName());
	T["label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
	T["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
	T["location"] = VectorToTable(Lua, Actor->GetActorLocation());
	T["rotation"] = RotatorToTable(Lua, Actor->GetActorRotation());
	T["scale"] = VectorToTable(Lua, Actor->GetActorScale3D());
	T["folder"] = TCHAR_TO_UTF8(*Actor->GetFolderPath().ToString());
	T["hidden"] = Actor->IsTemporarilyHiddenInEditor();

	// Tags
	if (Actor->Tags.Num() > 0)
	{
		sol::table Tags = Lua.create_table();
		for (int32 i = 0; i < Actor->Tags.Num(); i++)
			Tags[i + 1] = TCHAR_TO_UTF8(*Actor->Tags[i].ToString());
		T["tags"] = Tags;
	}

	// Layers
	if (Actor->Layers.Num() > 0)
	{
		sol::table LayerArr = Lua.create_table();
		for (int32 i = 0; i < Actor->Layers.Num(); i++)
			LayerArr[i + 1] = std::string(TCHAR_TO_UTF8(*Actor->Layers[i].ToString()));
		T["layers"] = LayerArr;
	}

	// Mobility
	if (USceneComponent* Root = Actor->GetRootComponent())
	{
		switch (Root->Mobility)
		{
			case EComponentMobility::Static:     T["mobility"] = "static"; break;
			case EComponentMobility::Stationary:  T["mobility"] = "stationary"; break;
			case EComponentMobility::Movable:     T["mobility"] = "movable"; break;
		}
	}

	return T;
}

// Surface trace: find ground position below a point
bool TraceGround(UWorld* World, const FVector& Start, FVector& OutLocation, FVector& OutNormal)
{
	FHitResult Hit;
	FVector End = Start - FVector(0, 0, 1000000.0);
	FCollisionQueryParams Params;
	Params.bTraceComplex = false;
	if (World->LineTraceSingleByChannel(Hit, Start, End, ECC_WorldStatic, Params))
	{
		OutLocation = Hit.ImpactPoint;
		OutNormal = Hit.ImpactNormal;
		return true;
	}
	OutLocation = Start;
	OutNormal = FVector::UpVector;
	return false;
}

ALandscapeProxy* FindLandscapeByIndex(UWorld* W, int32 Index)
{
	int32 Idx = 0;
	for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
	{
		if (Idx == Index) return *It;
		Idx++;
	}
	return nullptr;
}

FGuid GetDefaultLandscapeEditLayerGuid(ULandscapeInfo* Info)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	if (Info)
	{
		if (ALandscape* LandscapeActor = Info->LandscapeActor.Get())
		{
			const auto& EditLayers = LandscapeActor->GetEditLayers();
			if (!EditLayers.IsEmpty() && EditLayers[0])
			{
				return EditLayers[0]->GetGuid();
			}
		}
	}
#endif
	return FGuid();
}

} // namespace LuaBinding_LevelDesignPrivate

// ============================================================================
// Documentation
// ============================================================================

static TArray<FLuaFunctionDoc> LevelDesignDocs = {
	{ TEXT("open_level()"), TEXT("Open level design handle — verbs: add, remove, list, configure, sculpt, paint, auto_paint, create_landscape_layer, delete_landscape_layer, scatter, navigate, water, partition, info, map_check, serialize, get_heightmap, get_weightmap, help. Geometry scripting lives in the global geometry_create()."), TEXT("level table or nil") },
	{ TEXT("level:add(\"volume\", params)"), TEXT("Create a native box volume with a real editor brush. params={class, location, extent={x,y,z}, rotation?, label?, folder?}. Uses UActorFactory::CreateBrushForVolumeActor and refreshes navigation bounds when applicable."), TEXT("table or nil") },
	{ TEXT("level:add(\"spline\", params)"), TEXT("Author an actor SplineComponent with legacy {x,y,z} or rich points containing location, arrive_tangent/leave_tangent or tangent, rotation or roll, scale, and type. params={actor, component?, points, closed?=false, coordinate_space?=\"world|local\"}. Uses native spline lifecycle and returns point/segment count and length."), TEXT("table or nil") },
	{ TEXT("level:add(\"spline_meshes\", params)"), TEXT("Idempotently generate one native SplineMeshComponent per spline segment. params={actor, component?, mesh, material?, component_prefix?, forward_axis?=\"x|y|z\", scale_multiplier?={x,y}, collision?=false, cast_shadow?=true, affect_navigation?=false}."), TEXT("table or nil") },
	{ TEXT("level:list(\"splines\", filter?)"), TEXT("Read exact spline points, tangents, rotations, rolls, scales, types, length, generated mesh endpoints/banking, and native distance samples. filter={actor?, component?, coordinate_space?=\"world|local\", sample_count?, sample_distances?, include_meshes?=true}."), TEXT("table[] or nil") },
	{ TEXT("level:map_check(opts?)"), TEXT("Run Unreal's native headless Map Check on the current editor world; opts={deprecated_only?=false, clear_log?=true}. Returns exact per-run and current-page counts plus clean/pass state."), TEXT("table or nil") },
	{ TEXT("level:edit_layer(verb, params?)"), TEXT("Manage non-destructive landscape edit layers through the open_level() handle (UE 5.6+). Verbs: list, create, delete, set_visibility, set_locked, set_alpha."), TEXT("table, true, or nil") },
	{ TEXT("list_layers()"), TEXT("List all layers in the current editor world"), TEXT("string[]") },
	{ TEXT("create_layer(name)"), TEXT("Create a new layer"), TEXT("true or nil") },
	{ TEXT("delete_layer(name)"), TEXT("Delete a layer by name"), TEXT("true or nil") },
	{ TEXT("add_actor_to_layer(actor_name, layer_name)"), TEXT("Add an actor to a layer"), TEXT("true or nil") },
	{ TEXT("remove_actor_from_layer(actor_name, layer_name)"), TEXT("Remove an actor from a layer"), TEXT("true or nil") },
	{ TEXT("get_actors_in_layer(layer_name)"), TEXT("Get all actor labels in a given layer"), TEXT("string[]") },
	{ TEXT("duplicate_actor(name, opts?)"), TEXT("Duplicate an actor — opts: offset, new_label"), TEXT("table or nil") },
	{ TEXT("select_actor(name)"), TEXT("Select an actor by label or name"), TEXT("true or nil") },
	{ TEXT("deselect_all()"), TEXT("Clear the editor actor selection"), TEXT("true") },
	{ TEXT("get_selected_actors()"), TEXT("Get all currently selected actors in the editor"), TEXT("table[]") },
	{ TEXT("list_streaming_levels()"), TEXT("List all streaming sub-levels in the current world"), TEXT("table[]") },
	{ TEXT("set_streaming_level(name, opts)"), TEXT("Control a streaming level — opts: loaded, visible, location={x,y,z}, rotation={pitch,yaw,roll}"), TEXT("true or nil") },
	{ TEXT("add_streaming_level(package_path)"), TEXT("Add a streaming sub-level to the world"), TEXT("table or nil") },
	{ TEXT("remove_streaming_level(name)"), TEXT("Remove a streaming sub-level from the world"), TEXT("true or nil") },
	{ TEXT("create_level(path, opts?)"), TEXT("Create a new level/map — opts: world_partition, template (\"empty\"|\"blank\"|\"open_world\"|\"basic\"|full map path), open (default true). Missing templates fail before replacing the current map."), TEXT("table or nil") },
	{ TEXT("load_level(path)"), TEXT("Open/load a level in the editor by content path or filename"), TEXT("true or nil") },
	{ TEXT("save_level_as(path)"), TEXT("Save the current level to a new content path"), TEXT("true or nil") },
	{ TEXT("import_heightmap(params)"), TEXT("Import heightmap from file (.png 16-bit or .r16) — params: file, size?, scale?, material?, location?"), TEXT("table or nil") },
		{ TEXT("import_weightmap(params)"), TEXT("Import weightmap/splatmap from file (.png 8-bit grayscale) — params: file, landscape?, layer, region?"), TEXT("true or nil") },
		{ TEXT("add_component(actor, params)"), TEXT("Add a component to an actor — params: type (class name), name?, mesh?, material?"), TEXT("table or nil") },
		{ TEXT("remove_component(actor, name)"), TEXT("Remove a component from an actor by name"), TEXT("true or nil") },
		{ TEXT("configure_component(actor, name, params)"), TEXT("Configure a component — params: property bag, mesh?, material?, intensity?, color?"), TEXT("table or nil") },
		{ TEXT("tick_component(actor, name, opts?)"), TEXT("Drive a component TickComponent headlessly — opts: delta?(default 1/60), count?(default 1, max 600)"), TEXT("table or nil") },
		{ TEXT("get_actor_properties(actor, opts?)"), TEXT("Read UProperties on a level actor — opts: filter string, or {filter?, all?, changed_only?(default false)}. changed_only=true compares against CDO to only return modified properties."), TEXT("table[]") },
		{ TEXT("get_actor_property(actor, property)"), TEXT("Read a single property value from a level actor (tries actor then root component)"), TEXT("string or nil") },
		{ TEXT("set_actor_property(actor, property, value)"), TEXT("Atomically write one editable actor UProperty (tries actor then root component). Strings use UE text import; booleans/numbers are coerced. Inline edit-condition toggles are enabled automatically."), TEXT("ok boolean, details table") },
		{ TEXT("get_component_properties(actor, comp, opts?)"), TEXT("Read changed UProperties on a component — opts: filter string, or {filter?, all?, changed_only?(default true)}"), TEXT("table[]") },
	{ TEXT("list_actor_components(actor)"), TEXT("List all components on a level actor — returns array of {name, class}"), TEXT("table[]") },
	{ TEXT("group_actors(names)"), TEXT("Group 2+ actors via UActorGroupingUtils — pass labels/names (e.g. get_selected_actors())"), TEXT("table or nil") },
	{ TEXT("ungroup_actors(names)"), TEXT("Disband any groups the provided actors belong to"), TEXT("true or nil") },
	{ TEXT("move_actors_to_level(names, level_name)"), TEXT("Move actors into a streaming sub-level (UEditorLevelUtils::MoveActorsToLevel)"), TEXT("moved count or nil") },
	{ TEXT("copy_actors_to_level(names, level_name)"), TEXT("Copy actors into a loaded streaming sub-level (UEditorLevelUtils::CopyActorsToLevel)"), TEXT("copied count or nil") },
	{ TEXT("set_current_level(name)"), TEXT("Set the current editing level by short name — covers persistent + streaming (ULevelEditorSubsystem::SetCurrentLevelByName)"), TEXT("true or nil") },
	{ TEXT("set_streaming_level_class(name, class)"), TEXT("Swap a streaming level's class (e.g. LevelStreamingDynamic ↔ LevelStreamingAlwaysLoaded)"), TEXT("table or nil") },
	{ TEXT("create_streaming_level(params)"), TEXT("Create a new streaming level — params: {path, class?, move_selected?}"), TEXT("table or nil") },
	{ TEXT("save_all_levels()"), TEXT("Save dirty maps, build data and external actor/object packages for the active world's loaded levels, including saved actor deletions. Unrelated content assets are not saved."), TEXT("true or nil") },
	{ TEXT("build_lightmaps(opts?)"), TEXT("Build lightmaps — opts: {quality?=\"preview|medium|high|production\", reflection_captures?}"), TEXT("true or nil") },
	{ TEXT("select_all_actors()"), TEXT("Select every non-hidden actor + BSP model in the current world"), TEXT("selected count or nil") },
	{ TEXT("select_actor_children(opts?)"), TEXT("Select children of the current selection — opts: {recurse?(default true)}"), TEXT("true or nil") },
	{ TEXT("duplicate_actors(names, opts?)"), TEXT("Bulk-duplicate actors — opts: {offset?={x,y,z}}"), TEXT("array of actor tables or nil") },
	{ TEXT("convert_actors(names, new_class, opts?)"), TEXT("Convert actors to another class (accepts point|spot|directional|sky for light conversion) — opts: {static_mesh_package?}"), TEXT("converted count or nil") },
};

// ============================================================================
// Help text
// ============================================================================

static const char* LevelDesign_HelpText =
	"Level Design Tool — place actors, sculpt landscapes, scatter foliage\n"
	"\n"
	"add(type, params):\n"
	"  add(\"actor\", {class=\"/Game/BP_Wall\", location={x=0,y=0,z=0}, rotation?={yaw=90}, label?=\"Wall1\", folder?=\"Buildings\"})\n"
	"  add(\"actor\", {mesh=\"/Game/Meshes/SM_Floor\", location={x=0,y=0,z=0}})  -- spawns StaticMeshActor\n"
	"  add(\"volume\", {class=\"/Script/NavigationSystem.NavMeshBoundsVolume\", location={x=0,y=0,z=500}, extent={x=5000,y=5000,z=1000}, label?=\"NavBounds\"})\n"
	"  add(\"landscape\", {size=2017, scale?={x=100,y=100,z=100}, material?=\"/Game/M_Ground\",\n"
	"       noise?={amplitude=5000, frequency=0.002, octaves=4,\n"
	"              mode?=\"standard|turbulent|ridge\", lacunarity?=2.0, gain?=0.5}, flat_height?=0})  -- heights are world-space cm\n"
	"  add(\"foliage\", {foliage_type?=\"/Game/FT_Tree\", mesh?=\"/Game/SM_Tree\",\n"
	"       transforms=[{location,rotation?,scale?},...], replace_existing?=false})\n"
	"  add(\"instances\", {mesh=\"/Game/SM_Rock\", transforms=[{location,rotation?,scale?},...]})\n"
	"    Dense ordered 1..32768 transforms; location +/-1e8cm, rotation +/-1e6deg, scale magnitude 1e-6..1e4 (defaults1). Returns actor_path/component_path/instance_count.\n"
	"  add(\"folder\", {path=\"Buildings/House_01\"})\n"
	"  add(\"spline\", {actor=\"Road\", component=\"SplineComp\", coordinate_space?=\"world|local\", closed?=false,\n"
	"       points={{location={x,y,z}, tangent?={x,y,z}, arrive_tangent?={}, leave_tangent?={},\n"
	"                rotation?={pitch,yaw,roll}, roll?=12, scale?={x,y,z},\n"
	"                type?=\"linear|curve|constant|curve_clamped|curve_custom_tangent\"}, ...}})\n"
	"  add(\"spline_meshes\", {actor=\"Road\", component=\"SplineComp\", mesh=\"/Game/SM_Road\",\n"
	"       material?=\"/Game/M_Road\", forward_axis?=\"x|y|z\", scale_multiplier?={x=1,y=1},\n"
	"       collision?=false, component_prefix?=\"RoadSegment\"})\n"
	"  add(\"light\", {type=\"point|spot|directional|sky\", location?={}, rotation?={}, intensity?=10, color?=\"255,255,255\"})\n"
	"\n"
	"remove(type, id):\n"
	"  remove(\"actor\", \"Wall1\")  -- by label or internal name\n"
	"  remove(\"folder\", \"Buildings/House_01\")\n"
	"  remove(\"foliage\", {foliage_type?=\"/Game/FT_Tree\", mesh?=\"/Game/SM_Tree\", remove_type?=false})\n"
	"\n"
	"list(type?, filter?):\n"
	"  list(\"actors\")  -- all actors\n"
	"  list(\"actors\", {class=\"StaticMeshActor\", folder?=\"Buildings\", name?=\"Wall\"})  -- filtered\n"
	"  list(\"folders\")\n"
	"  list(\"landscapes\")\n"
	"  list(\"foliage\", {foliage_type?, mesh?, include_transforms?=false, limit?=256})\n"
	"  list(\"splines\", {actor?, component?, coordinate_space?=\"world|local\", sample_count?=0,\n"
	"       sample_distances?={0,500,1000}, include_meshes?=true})\n"
	"\n"
	"configure(type, id, params):\n"
	"  configure(\"actor\", \"Wall1\", {location?={}, rotation?={}, scale?={}, label?=\"NewName\",\n"
	"            folder?=\"NewFolder\", mesh?=\"/Game/NewMesh\", material?=\"/Game/NewMat\", property?={name=val}})\n"
	"  configure(\"landscape\", 0, {material?=\"/Game/M_Grass\"})  -- 0 = first landscape\n"
	"\n"
	"sculpt(params):\n"
	"  sculpt({landscape?=0, region={x1,y1,x2,y2}, mode=\"set|add|smooth|flatten|noise|hole|erode|hydraulic\",\n"
	"          height?=5000, amplitude?=3000, frequency?=0.005, octaves?=4, strength?=1.0,\n"
	"          noise_mode?=\"standard|turbulent|ridge\", lacunarity?=2.0, gain?=0.5})\n"
	"  sculpt({mode=\"hole\", region={...}})  -- punch a hole in landscape (fill=true to restore)\n"
	"  sculpt({mode=\"erode\", iterations?=5, threshold?=0.5, strength?=0.3})  -- thermal erosion\n"
	"  sculpt({mode=\"hydraulic\", iterations?=8, rain?=0.01, solubility?=0.01, evaporation?=0.5, capacity?=0.1})\n"
	"\n"
	"paint(params):\n"
	"  paint({landscape?=0, region={x1,y1,x2,y2}, layer=\"Grass\", weight?=255})\n"
	"  paint({landscape?=0, region={x1,y1,x2,y2}, layers={{name=\"Grass\",weight=200},{name=\"Rock\",weight=55}}})  -- multi-layer\n"
	"\n"
	"auto_paint(params) — paint by slope/height rules:\n"
	"  auto_paint({landscape?=0, noise_strength?=0.1, region?={x1,y1,x2,y2},  -- min/max height are world-space cm\n"
	"    layers={{name=\"Grass\",min_slope=0,max_slope=30,min_height=-99999,max_height=5000},\n"
	"            {name=\"Rock\",min_slope=30,max_slope=90},\n"
	"            {name=\"Snow\",min_height=8000,max_height=99999}}})\n"
	"\n"
	"create_landscape_layer(params):\n"
	"  create_landscape_layer({landscape?=0, name=\"Rock\", blend_method?=\"alpha|weight|none\",\n"
	"    hardness?=0.5, physical_material?=\"/Game/PM_Rock\"})\n"
	"\n"
	"delete_landscape_layer(params):\n"
	"  delete_landscape_layer({landscape?=0, name=\"Rock\"})  -- removes a paint layer from landscape\n"
	"\n"
	"scatter(params):\n"
	"  scatter({mesh=\"/Game/SM_Tree\", region={x1,y1,x2,y2}, count=200,\n"
	"           distribution?=\"random|grid\", align_to_surface?=true, seed?=0, as_foliage?=true})\n"
	"\n"
	"navigate(verb, params?):\n"
	"  navigate(\"build\")  -- trigger navmesh build\n"
	"  navigate(\"rebuild\")  -- full navmesh rebuild\n"
	"  navigate(\"cancel\")  -- cancel active build\n"
	"  navigate(\"info\")  -- returns navmesh status\n"
	"\n"
	"water(verb, params):  [requires Water plugin]\n"
	"  NOTE: To CREATE water bodies, use: water_spawn(\"ocean|lake|river|custom\", {x,y,z}, opts?)\n"
	"    water_spawn(\"ocean\", {x=0,y=0,z=0})\n"
	"    water_spawn(\"river\", {x=0,y=0,z=0}, {points={{x=0,y=0,z=0},{x=5000,y=0,z=0}}})\n"
	"    water_spawn(\"lake\", {x=0,y=0,z=0})\n"
	"  For existing water bodies:\n"
	"  water(\"sync\", {actor=\"River1\"})  -- sync spline after edits\n"
	"  water(\"set_width\", {actor=\"River1\", key=0.5, width=500})\n"
	"  water(\"set_depth\", {actor=\"River1\", key=0.5, depth=100})\n"
	"  water(\"set_velocity\", {actor=\"River1\", key=0.5, velocity=1.0})\n"
	"  Material editing lives in the global water_set_material(actor, slot, material_path):\n"
	"    water_set_material(\"River1\", \"water\", \"/Game/M_Water\")       -- slots: water|underwater|static_mesh|info\n"
	"  For the rest of the water API (buoyancy, zones, waves, exclusion volumes, ocean flood, ...) call the water_* globals directly.\n"
	"\n"
	"partition(verb, params?):\n"
	"  partition(\"enable\", {convert_actors?=false})  -- repair an existing partition; creating one or bulk externalizing actors requires convert_actors=true\n"
	"  partition(\"info\")  -- returns WP status, external actor packaging, grids, and data layers\n"
	"  partition(\"set_layer_state\", {layer=\"MyLayer\", state=\"activated|loaded|unloaded\", recursive?=false})\n"
	"  partition(\"set_streaming\", {enabled=true})\n"
	"  partition(\"configure_grid\", {cell_size=12800, loading_range=25600, debug_draw?=false})\n"
	"  partition(\"configure_actor\", {actor=\"District_A\", spatially_loaded=true, runtime_grid?=\"MainPartition\"})\n"
	"  partition(\"actor_descriptors\", {labels?={\"District_A\",\"Landmark\"}, pattern?=\"District\", limit?=100})\n"
	"    -- fresh editor descriptor readback: guid, package/path, transform/bounds, runtime grid, spatial and loaded state\n"
	"  partition(\"runtime_state\", {world?=\"pie|editor\", pie_instance?=0, labels?={...}, include_cell_actors?=false})\n"
	"    -- live sources, completion, cells, requested/effective Data Layer states, and requested actor presence/collision\n"
	"  partition(\"create_layer\", {name=\"LayerName\", path?=\"/Game/DataLayers/LayerName\", type?=\"runtime|editor\", initial_state?=\"unloaded|loaded|activated\"})\n"
	"  partition(\"delete_layer\", {name=\"LayerName\"})\n"
	"  partition(\"add_to_layer\", {actor=\"ActorLabel\", layer=\"LayerName\"})\n"
	"  partition(\"remove_from_layer\", {actor=\"ActorLabel\", layer=\"LayerName\"})\n"
	"  partition(\"get_layer_actors\", {name=\"LayerName\"})  -- returns list of actor labels\n"
	"\n"
	"geometry(params):  [requires GeometryScripting plugin]\n"
	"  geometry({type=\"box\", size={x=100,y=100,z=100}, save=\"/Game/Gen/MyBox\", spawn_location?={x=0,y=0,z=0}})\n"
	"  geometry({type=\"sphere\", radius=50, steps?=16, save=\"/Game/Gen/MySphere\"})\n"
	"  geometry({type=\"cylinder\", radius=50, height=100, steps?=12, save=\"/Game/Gen/MyCyl\"})\n"
	"  geometry({type=\"cone\", base_radius=50, top_radius=5, height=100, save=\"/Game/Gen/MyCone\"})\n"
	"  geometry({type=\"capsule\", radius=30, length=75, save=\"/Game/Gen/MyCapsule\"})\n"
	"  geometry({type=\"boolean\", target=\"/Game/MeshA\", tool=\"/Game/MeshB\", operation=\"subtract|union|intersect\", save=\"/Game/Gen/Result\"})\n"
	"\n"
	"add(\"landscape_spline\", {landscape?=0, points=[{x,y,z},...], width?=500, falloff?=200, layer?=\"Road\"}):\n"
	"  Creates landscape spline (road/river carved into terrain)\n"
	"\n"
	"list(\"landscape_splines\"):\n"
	"  Returns all landscape spline segments\n"
	"\n"
	"import_heightmap(params):\n"
	"  import_heightmap({file=\"/path/to/heightmap.png\", size?=2017, scale?={x=100,y=100,z=100},\n"
	"                    material?=\"/Game/M_Ground\", location?={x=0,y=0,z=0}})\n"
	"  Imports a heightmap file (.png 16-bit or .r16) to create a new landscape\n"
	"\n"
	"import_weightmap(params):\n"
	"  import_weightmap({file=\"/path/to/splatmap.png\", landscape?=0, layer=\"Grass\",\n"
	"                    region?={x1=0,y1=0,x2=504,y2=504}})\n"
	"  Imports a weightmap/splatmap file (8-bit grayscale) onto an existing landscape layer\n"
	"\n"
	"info():\n"
	"  Returns {actor_count, landscape_count, foliage_types, folders, bounds}\n"
	"\n"
	"map_check(opts?):\n"
	"  Runs Unreal's native MAP CHECK command without opening UI\n"
	"  opts={deprecated_only?=false, clear_log?=true}\n"
	"  Returns per-run {errors,warnings,issue_count,passed,clean}; page_* fields are cumulative when clear_log=false\n"
	"  Also returns {ok,engine_result,world_name,package_name,duration_ms,message_log}\n"
	"\n"
	"serialize(mode?):\n"
	"  serialize() or serialize(\"script\") — returns Lua script string that recreates the entire level\n"
	"  serialize(\"table\") — returns array of detailed actor tables with mesh, materials, light, scale, components\n"
	"  Captures actors, lights, foliage, folders so a level can be recreated or inspected\n"
	"\n"
	"save():\n"
	"  Saves the current level\n"
	"\n"
	"configure(\"actor\", name, {add_layer?=\"LayerName\", remove_layer?=\"LayerName\", ...}):\n"
	"  Add/remove actor layer membership via configure\n"
	"\n"
	"Layer management (global functions):\n"
	"  list_layers()  -- returns array of all layer names\n"
	"  create_layer(\"MyLayer\")  -- create a new layer\n"
	"  delete_layer(\"MyLayer\")  -- delete a layer\n"
	"  add_actor_to_layer(\"Wall1\", \"MyLayer\")  -- add actor to layer\n"
	"  remove_actor_from_layer(\"Wall1\", \"MyLayer\")  -- remove actor from layer\n"
	"  get_actors_in_layer(\"MyLayer\")  -- returns array of actor labels in layer\n"
	"\n"
	"Actor duplication & selection (global functions):\n"
	"  duplicate_actor(\"Wall1\", {offset={x=100,y=0,z=0}, new_label=\"Wall2\"})  -- duplicate with offset\n"
	"  select_actor(\"Wall1\")  -- add actor to selection\n"
	"  deselect_all()  -- clear selection\n"
	"  get_selected_actors()  -- returns array of {name, label, class, location, rotation, ...}\n"
	"\n"
	"Component management (global functions):\n"
	"  add_component(\"MyActor\", {type=\"PointLightComponent\", name?=\"MyLight\"})\n"
	"  add_component(\"MyActor\", {type=\"StaticMeshComponent\", name?=\"MeshComp\", mesh?=\"/Game/SM_Rock\"})\n"
	"  add_component(\"MyActor\", {type=\"AudioComponent\", name?=\"Audio\"})\n"
	"  remove_component(\"MyActor\", \"MyLight\")\n"
	"  configure_component(\"MyActor\", \"MyLight\", {intensity=5000, color=\"255,200,100\"})\n"
	"  configure_component(\"MyActor\", \"MeshComp\", {mesh=\"/Game/SM_Tree\", material=\"/Game/M_Bark\"})\n"
	"  configure_component(\"MyActor\", \"CompName\", {property={PropName=\"Value\"}})\n"
	"  local ok, details = set_actor_property(\"PostProcessVolume_0\", \"bUnbound\", true)\n"
	"  -- actor properties are tried first, then the root component; enum failures list valid values\n"
	"\n"
	"level:edit_layer(verb, params) — landscape edit layers (non-destructive, UE 5.6+):\n"
	"  local level = open_level()\n"
	"  level:edit_layer(\"list\", {landscape?=0})  -- returns all edit layers\n"
	"  level:edit_layer(\"create\", {landscape?=0, name=\"Mountains\"})\n"
	"  level:edit_layer(\"delete\", {landscape?=0, name=\"Mountains\"})\n"
	"  level:edit_layer(\"set_visibility\", {landscape?=0, name=\"Mountains\", visible=false})\n"
	"  level:edit_layer(\"set_locked\", {landscape?=0, name=\"Mountains\", locked=true})\n"
	"  level:edit_layer(\"set_alpha\", {landscape?=0, name=\"Mountains\", heightmap_alpha?=0.5, weightmap_alpha?=1.0})\n"
	"\n"
	"hlod(verb) — HLOD generation:\n"
	"  hlod(\"build\")  -- trigger HLOD build\n"
	"  hlod(\"info\")   -- get HLOD actor count\n";

// ============================================================================
// Binding
// ============================================================================

static void BindLevelDesign(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	Lua.set_function("open_level", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		UWorld* World = GetEditorWorld();
		if (!World)
		{
			Session.Log(TEXT("[FAIL] open_level() -> no editor world"));
			return sol::lua_nil;
		}

		sol::table LevelObj = LuaView.create_table();
		LevelObj["_help_text"] = LevelDesign_HelpText;
		LevelObj["world_name"] = TCHAR_TO_UTF8(*World->GetName());

		// ================================================================
		// help()
		// ================================================================
		LevelObj.set_function("help", [](sol::table self, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			sol::optional<std::string> H = self["_help_text"];
			if (H.has_value()) return sol::make_object(Lua, H.value());
			return sol::lua_nil;
		});

		// ================================================================
		// save()
		// ================================================================
		LevelObj.set_function("save", [&Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			ULevelEditorSubsystem* LevelSub = NeoLuaSubsystem::GetEditor<ULevelEditorSubsystem>();
			UWorld* W = GetEditorWorld();
			ULevel* CurrentLevel = W ? W->GetCurrentLevel() : nullptr;
			if (CurrentLevel &&
				!Session.EnsurePackageEditable(
					CurrentLevel->GetOutermost(),
					TEXT("save level"),
					/*bForceRefresh=*/true))
			{
				return sol::make_object(Lua, false);
			}
			if (CurrentLevel && CurrentLevel->MapBuildData &&
				!Session.EnsurePackageEditable(
					CurrentLevel->MapBuildData->GetOutermost(),
					TEXT("save level build data"),
					/*bForceRefresh=*/true))
			{
				return sol::make_object(Lua, false);
			}
			if (LevelSub && LevelSub->SaveCurrentLevel())
			{
				Session.Log(TEXT("[OK] save()"));
				return sol::make_object(Lua, true);
			}
			const FString PkgName = (W && W->GetOutermost()) ? W->GetOutermost()->GetName() : FString(TEXT("?"));
			Session.Log(FString::Printf(TEXT("[FAIL] save() -> could not save level '%s'. Check writable package path, dirty-map state, and source-control checkout status."), *PkgName));
			return sol::lua_nil;
		});

		// ================================================================
		// map_check(opts?) — native, headless editor Map Check
		//
		// UEditorEngine::Map_Check is exported but private in supported engine
		// versions. Dispatch the public editor command used by Level Editor
		// actions and EditorBuildUtils instead. FMessageLog's Warning count
		// includes errors, so subtract errors exactly as the engine does for
		// its completion summary.
		// ================================================================
		LevelObj.set_function("map_check", [&Session](sol::table /*self*/,
			sol::optional<sol::object> Opts, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!GEditor || !W)
			{
				Session.Log(TEXT("[FAIL] map_check() -> no editor world"));
				return sol::lua_nil;
			}
			if (!IsInGameThread())
			{
				Session.Log(TEXT("[FAIL] map_check() -> must run on the game thread"));
				return sol::lua_nil;
			}
			if (!GWarn)
			{
				Session.Log(TEXT("[FAIL] map_check() -> editor feedback context is unavailable"));
				return sol::lua_nil;
			}
			if (!IsValid(W) || W->bIsTearingDown || !W->PersistentLevel)
			{
				Session.Log(TEXT("[FAIL] map_check() -> editor world is invalid or tearing down"));
				return sol::lua_nil;
			}
			if (W->WorldType != EWorldType::Editor)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] map_check() -> current world type is %s, expected Editor"),
					GetWorldTypeName(W->WorldType)));
				return sol::lua_nil;
			}
			if (GEditor->PlayWorld)
			{
				Session.Log(TEXT("[FAIL] map_check() -> stop PIE before checking the editor map"));
				return sol::lua_nil;
			}

			bool bDeprecatedOnly = false;
			bool bClearLog = true;
			if (Opts.has_value())
			{
				const sol::object OptionsObject = Opts.value();
				if (OptionsObject.valid() && OptionsObject.get_type() != sol::type::lua_nil)
				{
					if (OptionsObject.get_type() != sol::type::table)
					{
						Session.Log(TEXT("[FAIL] map_check() -> opts must be a table"));
						return sol::lua_nil;
					}
					const sol::table Options = OptionsObject.as<sol::table>();
					auto ReadOptionalBool = [&Session, &Options](const char* Key, bool& OutValue) -> bool
					{
						const sol::object Value = Options[Key];
						if (!Value.valid() || Value.get_type() == sol::type::lua_nil)
						{
							return true;
						}
						if (Value.get_type() != sol::type::boolean)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] map_check() -> '%s' must be boolean"), UTF8_TO_TCHAR(Key)));
							return false;
						}
						OutValue = Value.as<bool>();
						return true;
					};
					if (!ReadOptionalBool("deprecated_only", bDeprecatedOnly) ||
						!ReadOptionalBool("clear_log", bClearLog))
					{
						return sol::lua_nil;
					}
				}
			}

			static bool bMapCheckRunning = false;
			if (bMapCheckRunning)
			{
				Session.Log(TEXT("[FAIL] map_check() -> a Map Check is already running"));
				return sol::lua_nil;
			}
			TGuardValue<bool> ReentrancyGuard(bMapCheckRunning, true);

			FMessageLog PreMapCheckLog(TEXT("MapCheck"));
			const int32 PrePageErrors = PreMapCheckLog.NumMessages(EMessageSeverity::Error);
			const int32 PrePageWarningAndErrors = PreMapCheckLog.NumMessages(EMessageSeverity::Warning);
			const int32 PrePageWarnings = FMath::Max(0, PrePageWarningAndErrors - PrePageErrors);

			const double StartSeconds = FPlatformTime::Seconds();
			FOutputDeviceNull Output;
			FString Command = bDeprecatedOnly
				? TEXT("MAP CHECKDEP DONTDISPLAYDIALOG")
				: TEXT("MAP CHECK DONTDISPLAYDIALOG");
			if (!bClearLog)
			{
				Command += TEXT(" NOCLEARLOG");
			}
			const bool bExecuted = GEditor->Exec(W, *Command, Output);
			const double DurationMs = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
			if (!bExecuted)
			{
				Session.Log(TEXT("[FAIL] map_check() -> native editor command returned false"));
				return sol::lua_nil;
			}

			FMessageLog MapCheckLog(TEXT("MapCheck"));
			const int32 PageErrorCount = MapCheckLog.NumMessages(EMessageSeverity::Error);
			const int32 PageWarningAndErrorCount = MapCheckLog.NumMessages(EMessageSeverity::Warning);
			const int32 PageWarningCount = FMath::Max(0, PageWarningAndErrorCount - PageErrorCount);
			const int32 ErrorCount = bClearLog
				? PageErrorCount
				: FMath::Max(0, PageErrorCount - PrePageErrors);
			const int32 WarningCount = bClearLog
				? PageWarningCount
				: FMath::Max(0, PageWarningCount - PrePageWarnings);

			sol::table Result = Lua.create_table();
			Result["ok"] = true;
			Result["engine_result"] = bExecuted;
			Result["passed"] = ErrorCount == 0;
			Result["clean"] = ErrorCount == 0 && WarningCount == 0;
			Result["errors"] = ErrorCount;
			Result["warnings"] = WarningCount;
			Result["error_count"] = ErrorCount;
			Result["warning_count"] = WarningCount;
			Result["issue_count"] = ErrorCount + WarningCount;
			Result["page_error_count"] = PageErrorCount;
			Result["page_warning_count"] = PageWarningCount;
			Result["page_issue_count"] = PageErrorCount + PageWarningCount;
			Result["deprecated_only"] = bDeprecatedOnly;
			Result["clear_log"] = bClearLog;
			Result["world_name"] = TCHAR_TO_UTF8(*W->GetName());
			Result["package_name"] = TCHAR_TO_UTF8(*W->GetOutermost()->GetName());
			Result["duration_ms"] = DurationMs;
			Result["message_log"] = "MapCheck";

			Session.Log(FString::Printf(
				TEXT("[OK] map_check() -> %d error(s), %d warning(s), %.3f ms"),
				ErrorCount,
				WarningCount,
				DurationMs));
			return Result;
		});

		// ================================================================
		// info()
		// ================================================================
		LevelObj.set_function("info", [&Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] info() -> no world")); return sol::lua_nil; }

			int32 ActorCount = 0;
			int32 LandscapeCount = 0;
			int32 LightCount = 0;
			TSet<FName> Folders;
			FBox Bounds(ForceInit);

			for (TActorIterator<AActor> It(W); It; ++It)
			{
				AActor* A = *It;
				if (!A || A->IsA<AWorldSettings>()) continue;
				ActorCount++;
				if (A->IsA<ALandscapeProxy>()) LandscapeCount++;
				if (A->FindComponentByClass<ULightComponent>()) LightCount++;
				FName Folder = A->GetFolderPath();
				if (!Folder.IsNone()) Folders.Add(Folder);
				FVector Origin, Extent;
				A->GetActorBounds(false, Origin, Extent);
				if (!Extent.IsNearlyZero())
					Bounds += FBox(Origin - Extent, Origin + Extent);
			}

				sol::table R = Lua.create_table();
				const FString PackageName = W->GetOutermost() ? W->GetOutermost()->GetName() : FString();
				R["package_name"] = TCHAR_TO_UTF8(*PackageName);
				R["path"] = TCHAR_TO_UTF8(*PackageName);
				R["world_name"] = TCHAR_TO_UTF8(*W->GetName());
				R["actor_count"] = ActorCount;
				R["landscape_count"] = LandscapeCount;
				R["light_count"] = LightCount;
				R["world_partition"] = W->IsPartitionedWorld();
			R["folder_count"] = Folders.Num();

			sol::table FolderList = Lua.create_table();
			int32 Idx = 1;
			for (const FName& F : Folders) FolderList[Idx++] = TCHAR_TO_UTF8(*F.ToString());
			R["folders"] = FolderList;

			if (Bounds.IsValid)
			{
				R["bounds_min"] = VectorToTable(Lua, Bounds.Min);
				R["bounds_max"] = VectorToTable(Lua, Bounds.Max);
			}

			Session.Log(FString::Printf(TEXT("[OK] info() -> %d actors, %d landscapes, %d lights, %d folders"),
				ActorCount, LandscapeCount, LightCount, Folders.Num()));
			return R;
		});

		// ================================================================
		// serialize(mode?) — export level state as a Lua script or actor table
		//   serialize()         → Lua script string that recreates the level
		//   serialize("script") → same as above
		//   serialize("table")  → array of detailed actor tables
		// ================================================================
		LevelObj.set_function("serialize", [&Session](sol::table /*self*/,
			sol::optional<std::string> Mode, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] serialize() -> no world")); return sol::lua_nil; }

			FString FMode = Mode.has_value() ? NeoLuaStr::ToFStringOpt(Mode) : TEXT("script");

			if (FMode.Equals(TEXT("table"), ESearchCase::IgnoreCase))
			{
				// Return detailed table of all actors (uses basic ActorToTable + extras)
				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				for (TActorIterator<AActor> It(W); It; ++It)
				{
					AActor* A = *It;
					if (!A || A->IsA<AWorldSettings>()) continue;

					sol::table T = ActorToTable(Lua, A);

					// Add scale
					FVector Scale = A->GetActorScale3D();
					if (!Scale.Equals(FVector::OneVector, 0.01))
						T["scale"] = VectorToTable(Lua, Scale);

					// Add mesh path
					if (UStaticMeshComponent* SMC = A->FindComponentByClass<UStaticMeshComponent>())
					{
						if (UStaticMesh* SM = SMC->GetStaticMesh())
							T["mesh"] = TCHAR_TO_UTF8(*SM->GetPathName());
						int32 NumMats = SMC->GetNumMaterials();
						if (NumMats > 0)
						{
							sol::table Mats = Lua.create_table();
							for (int32 mi = 0; mi < NumMats; mi++)
								if (UMaterialInterface* Mat = SMC->GetMaterial(mi))
									Mats[mi + 1] = TCHAR_TO_UTF8(*Mat->GetPathName());
							T["materials"] = Mats;
						}
					}

					// Add light properties
					if (ULightComponent* LC = A->FindComponentByClass<ULightComponent>())
					{
						sol::table Light = Lua.create_table();
						if (A->IsA<APointLight>())           Light["type"] = "point";
						else if (A->IsA<ASpotLight>())        Light["type"] = "spot";
						else if (A->IsA<ADirectionalLight>()) Light["type"] = "directional";
						else if (A->IsA<ASkyLight>())         Light["type"] = "sky";
						Light["intensity"] = LC->Intensity;
						FLinearColor Color = LC->GetLightColor();
						Light["color"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%d,%d,%d"),
							FMath::RoundToInt(Color.R * 255), FMath::RoundToInt(Color.G * 255), FMath::RoundToInt(Color.B * 255)));
						T["light"] = Light;
					}

					// Add blueprint class
					if (A->GetClass()->ClassGeneratedBy)
						T["blueprint"] = TCHAR_TO_UTF8(*A->GetClass()->ClassGeneratedBy->GetPathName());

					Results[Idx++] = T;
				}
				Session.Log(FString::Printf(TEXT("[OK] serialize(\"table\") -> %d actors"), Idx - 1));
				return Results;
			}

			// Default: generate Lua script
			FString Script = LevelSerializerUtils::GenerateScript(W);

			// Count actors for log
			int32 ActorCount = 0;
			for (TActorIterator<AActor> It(W); It; ++It)
			{
				if (*It && !(*It)->IsA<AWorldSettings>()) ActorCount++;
			}

			Session.Log(FString::Printf(TEXT("[OK] serialize() -> %d actors, %d chars of Lua script"),
				ActorCount, Script.Len()));
			return sol::make_object(Lua, std::string(TCHAR_TO_UTF8(*Script)));
		});

		// ================================================================
		// add(type, params)
		// ================================================================
		LevelObj.set_function("add", [&Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] add -> no editor world")); return sol::lua_nil; }

			// ---- add("volume", {...}) ----
			if (FType.Equals(TEXT("volume"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> params required"));
					return sol::lua_nil;
				}

				sol::table P = Params.value();
				const FString ClassName = NeoLuaStr::ToFString(
					P.get_or("class", std::string()));
				if (ClassName.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> 'class' is required"));
					return sol::lua_nil;
				}

				UClass* VolumeClass = NeoLuaAsset::Resolve<UClass>(ClassName);
				if (!VolumeClass)
				{
					VolumeClass = FindObject<UClass>(nullptr, *ClassName);
				}
				if (!VolumeClass || !VolumeClass->IsChildOf(AVolume::StaticClass()))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] add(\"volume\") -> class '%s' is not an AVolume subclass"),
						*ClassName));
					return sol::lua_nil;
				}

				const sol::optional<sol::table> ExtentTable =
					P.get<sol::optional<sol::table>>("extent");
				if (!ExtentTable.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> extent={x,y,z} is required"));
					return sol::lua_nil;
				}

				const FVector Extent = TableToVector(ExtentTable.value()).GetAbs();
				if (!FMath::IsFinite(Extent.X)
					|| !FMath::IsFinite(Extent.Y)
					|| !FMath::IsFinite(Extent.Z)
					|| Extent.GetMin() <= KINDA_SMALL_NUMBER)
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> extent components must be finite and greater than zero"));
					return sol::lua_nil;
				}

				FVector Location = FVector::ZeroVector;
				FRotator Rotation = FRotator::ZeroRotator;
				if (auto L = P.get<sol::optional<sol::table>>("location"))
				{
					Location = TableToVector(L.value());
				}
				if (auto R = P.get<sol::optional<sol::table>>("rotation"))
				{
					Rotation = TableToRotator(R.value());
				}

				if (!GEditor || !W->GetCurrentLevel())
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> editor/current level unavailable"));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(
					NSLOCTEXT("AIK", "LDAddVolume", "Level Design: Add Volume"));
				AVolume* Volume = Cast<AVolume>(GEditor->AddActor(
					W->GetCurrentLevel(),
					VolumeClass,
					FTransform(Rotation, Location),
					/*bSilent=*/true,
					RF_Transactional,
					/*bSelectActor=*/false));
				if (!Volume)
				{
					Session.Log(TEXT("[FAIL] add(\"volume\") -> spawn failed"));
					return sol::lua_nil;
				}

				Volume->Modify();
				if (auto Label = P.get<sol::optional<std::string>>("label"))
				{
					Volume->SetActorLabel(NeoLuaStr::ToFStringOpt(Label));
				}
				if (auto Folder = P.get<sol::optional<std::string>>("folder"))
				{
					Volume->SetFolderPath(FName(NeoLuaStr::ToFStringOpt(Folder)));
				}

				UCubeBuilder* Builder = NewObject<UCubeBuilder>();
				Builder->Modify();
				Builder->X = Extent.X * 2.0;
				Builder->Y = Extent.Y * 2.0;
				Builder->Z = Extent.Z * 2.0;
				UActorFactory::CreateBrushForVolumeActor(Volume, Builder);

				const FBox BuiltBounds = Volume->GetComponentsBoundingBox(true);
				const FVector BuiltExtent = BuiltBounds.GetExtent();
				if (!BuiltBounds.IsValid
					|| BuiltExtent.GetMin() <= KINDA_SMALL_NUMBER)
				{
					if (UEditorActorSubsystem* ActorSub =
						NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>())
					{
						ActorSub->DestroyActor(Volume);
					}
					Session.Log(TEXT("[FAIL] add(\"volume\") -> native brush construction produced empty bounds; actor rolled back"));
					return sol::lua_nil;
				}

				if (ANavMeshBoundsVolume* NavBounds =
					Cast<ANavMeshBoundsVolume>(Volume))
				{
					if (UNavigationSystemV1* NavSystem =
						FNavigationSystem::GetCurrent<UNavigationSystemV1>(W))
					{
						NavSystem->OnNavigationBoundsUpdated(NavBounds);
					}
				}

				W->MarkPackageDirty();
				sol::table Result = ActorToTable(Lua, Volume);
				Result["volume_built"] = true;
				Result["extent"] = VectorToTable(Lua, BuiltExtent);
				Result["requested_extent"] = VectorToTable(Lua, Extent);
				Session.Log(FString::Printf(
					TEXT("[OK] add(\"volume\") -> %s extent=(%g, %g, %g)"),
					*Volume->GetActorLabel(),
					BuiltExtent.X,
					BuiltExtent.Y,
					BuiltExtent.Z));
				return Result;
			}

			// ---- add("actor", {...}) ----
			if (FType.Equals(TEXT("actor"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"actor\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				FVector Location = FVector::ZeroVector;
				FRotator Rotation = FRotator::ZeroRotator;
				if (auto L = P.get<sol::optional<sol::table>>("location")) Location = TableToVector(L.value());
				if (auto R = P.get<sol::optional<sol::table>>("rotation")) Rotation = TableToRotator(R.value());

				std::string ClassStr = P.get_or("class", std::string());
				std::string MeshStr = P.get_or("mesh", std::string());
				std::string LabelStr = P.get_or("label", std::string());
				std::string FolderStr = P.get_or("folder", std::string());

				TOptional<EComponentMobility::Type> RequestedMobility;
				if (auto MobilityValue = P.get<sol::optional<std::string>>("mobility"))
				{
					EComponentMobility::Type ParsedMobility = EComponentMobility::Static;
					const FString MobilityText = NeoLuaStr::ToFStringOpt(MobilityValue);
					if (!TryParseActorMobility(MobilityText, ParsedMobility))
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] add(\"actor\") -> invalid mobility '%s' (expected static, stationary, or movable)"),
							*MobilityText));
						return sol::lua_nil;
					}
					RequestedMobility = ParsedMobility;
				}

				AActor* NewActor = nullptr;

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddActor", "Level Design: Add Actor"));

				if (!MeshStr.empty())
				{
					UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
					if (!ActorSub) { Session.Log(TEXT("[FAIL] add(\"actor\") -> no actor subsystem")); return sol::lua_nil; }

					// Spawn from mesh asset
					UObject* MeshObj = NeoLuaAsset::Resolve<UObject>(NeoLuaStr::ToFString(MeshStr));
					if (!MeshObj)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"actor\") -> mesh '%s' not found"),
							UTF8_TO_TCHAR(MeshStr.c_str())));
						return sol::lua_nil;
					}
					NewActor = ActorSub->SpawnActorFromObject(MeshObj, Location, Rotation);
				}
				else if (!ClassStr.empty())
				{
					// Spawn from class
					FString FClass = NeoLuaStr::ToFString(ClassStr);
					UClass* ActorClass = NeoLuaAsset::Resolve<UClass>(FClass);
					if (!ActorClass)
					{
						// Try finding by short name
						ActorClass = FindObject<UClass>(nullptr, *FClass);
					}
					if (!ActorClass)
					{
						// TObjectIterator fallback
						FString ClassLower = FClass.ToLower();
						for (TObjectIterator<UClass> It; It; ++It)
						{
							if (It->IsChildOf(AActor::StaticClass()) && It->GetName().ToLower() == ClassLower)
							{
								ActorClass = *It;
								break;
							}
						}
					}
					if (!ActorClass)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"actor\") -> class '%s' not found"), *FClass));
						return sol::lua_nil;
					}
					if (!ActorClass->IsChildOf(AActor::StaticClass()))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"actor\") -> class '%s' is not an actor"), *FClass));
						return sol::lua_nil;
					}
					if (!GEditor || !W->GetCurrentLevel())
					{
						Session.Log(TEXT("[FAIL] add(\"actor\") -> editor/current level unavailable"));
						return sol::lua_nil;
					}

					NewActor = GEditor->AddActor(
						W->GetCurrentLevel(),
						ActorClass,
						FTransform(Rotation, Location),
						/*bSilent=*/true,
						RF_Transactional,
						/*bSelectActor=*/false);
				}
				else
				{
					Session.Log(TEXT("[FAIL] add(\"actor\") -> 'class' or 'mesh' required"));
					return sol::lua_nil;
				}

				if (!NewActor)
				{
					Session.Log(TEXT("[FAIL] add(\"actor\") -> spawn failed. Verify the class/mesh path resolves, the editor world is valid, and the spawn transform is legal."));
					return sol::lua_nil;
				}

				// Apply optional label
				if (!LabelStr.empty())
					NewActor->SetActorLabel(NeoLuaStr::ToFString(LabelStr));

				// Apply optional folder
				if (!FolderStr.empty())
					NewActor->SetFolderPath(FName(NeoLuaStr::ToFString(FolderStr)));

				// Apply optional scale
				if (auto ScaleT = P.get<sol::optional<sol::table>>("scale"))
				{
					FVector Scale = TableToVector(ScaleT.value());
					NewActor->SetActorScale3D(Scale);
				}

				// Apply and verify optional mobility. Sequencer cannot evaluate a
				// transform track onto a static scene component, so silently
				// ignoring this field produces a valid timeline that never moves.
				if (RequestedMobility.IsSet())
				{
					USceneComponent* Root = NewActor->GetRootComponent();
					if (!Root)
					{
						if (UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>())
						{
							ActorSub->DestroyActor(NewActor);
						}
						Session.Log(TEXT("[FAIL] add(\"actor\") -> requested mobility but spawned actor has no root scene component; actor rolled back"));
						return sol::lua_nil;
					}

					Root->SetMobility(RequestedMobility.GetValue());
					if (Root->Mobility != RequestedMobility.GetValue())
					{
						if (UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>())
						{
							ActorSub->DestroyActor(NewActor);
						}
						Session.Log(TEXT("[FAIL] add(\"actor\") -> mobility write did not persist; actor rolled back"));
						return sol::lua_nil;
					}
				}

				// Apply optional material override
				std::string MatStr = P.get_or("material", std::string());
				if (!MatStr.empty())
				{
					if (UStaticMeshComponent* SMC = NewActor->FindComponentByClass<UStaticMeshComponent>())
					{
						UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFString(MatStr));
						if (Mat) SMC->SetMaterial(0, Mat);
					}
				}

				Session.Log(FString::Printf(TEXT("[OK] add(\"actor\") -> %s at (%.0f, %.0f, %.0f)"),
					*NewActor->GetActorLabel(), Location.X, Location.Y, Location.Z));
				return ActorToTable(Lua, NewActor);
			}

			// ---- add("folder", {path=...}) ----
			if (FType.Equals(TEXT("folder"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"folder\") -> {path=..} required")); return sol::lua_nil; }
				std::string PathStr = Params.value().get_or("path", std::string());
				if (PathStr.empty()) { Session.Log(TEXT("[FAIL] add(\"folder\") -> path required")); return sol::lua_nil; }

				::FName FolderName(NeoLuaStr::ToFString(PathStr));
				FFolder WorldRoot = FFolder::GetWorldRootFolder(W);
				FFolder NewFolder(WorldRoot.GetRootObject(), FolderName);
				bool bOK = FActorFolders::Get().CreateFolder(*W, NewFolder);
				if (bOK)
					Session.Log(FString::Printf(TEXT("[OK] add(\"folder\", \"%s\")"), *FolderName.ToString()));
				else
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"folder\", \"%s\") -> creation failed"), *FolderName.ToString()));
				return bOK ? sol::make_object(Lua, true) : sol::lua_nil;
			}

			// ---- add("light", {type=..., location?, rotation?, intensity?, color?}) ----
			if (FType.Equals(TEXT("light"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"light\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string LightType = P.get_or("type", std::string("point"));

				FVector Location = FVector::ZeroVector;
				FRotator Rotation = FRotator::ZeroRotator;
				if (auto L = P.get<sol::optional<sol::table>>("location")) Location = TableToVector(L.value());
				if (auto R = P.get<sol::optional<sol::table>>("rotation")) Rotation = TableToRotator(R.value());

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddLight", "Level Design: Add Light"));

				UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
				if (!ActorSub) { Session.Log(TEXT("[FAIL] add(\"light\") -> editor actor subsystem unavailable. Retry from an editor world with UEditorActorSubsystem loaded.")); return sol::lua_nil; }
				AActor* LightActor = nullptr;
				FString FLightType = NeoLuaStr::ToFString(LightType);

				if (FLightType.Equals(TEXT("point"), ESearchCase::IgnoreCase))
					LightActor = ActorSub->SpawnActorFromClass(APointLight::StaticClass(), Location, Rotation);
				else if (FLightType.Equals(TEXT("spot"), ESearchCase::IgnoreCase))
					LightActor = ActorSub->SpawnActorFromClass(ASpotLight::StaticClass(), Location, Rotation);
				else if (FLightType.Equals(TEXT("directional"), ESearchCase::IgnoreCase))
					LightActor = ActorSub->SpawnActorFromClass(ADirectionalLight::StaticClass(), Location, Rotation);
				else if (FLightType.Equals(TEXT("sky"), ESearchCase::IgnoreCase))
					LightActor = ActorSub->SpawnActorFromClass(ASkyLight::StaticClass(), Location, Rotation);
				else
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"light\") -> unknown type '%s' (point|spot|directional|sky)"), *FLightType));
					return sol::lua_nil;
				}

				if (!LightActor) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"light\") -> spawn failed for type '%s'. Verify the editor world is valid and the spawn location is not blocked."), *FLightType)); return sol::lua_nil; }

				// Set intensity and color
				if (ULightComponent* LC = LightActor->FindComponentByClass<ULightComponent>())
				{
					if (auto I = P.get<sol::optional<double>>("intensity")) LC->SetIntensity(static_cast<float>(I.value()));
					std::string ColorStr = P.get_or("color", std::string());
					if (!ColorStr.empty())
					{
						FString FColorStr = NeoLuaStr::ToFString(ColorStr);
						// Support both "R,G,B" CSV format and UE "(R=255,G=255,B=255)" format
						FColor C;
						if (FColorStr.Contains(TEXT(",")))
						{
							TArray<FString> Parts;
							FColorStr.ParseIntoArray(Parts, TEXT(","), true);
							if (Parts.Num() >= 3)
								C = FColor(FCString::Atoi(*Parts[0]), FCString::Atoi(*Parts[1]), FCString::Atoi(*Parts[2]));
						}
						else
						{
							C.InitFromString(FColorStr);
						}
						LC->SetLightColor(FLinearColor(C));
					}
				}

				std::string FolderStr = P.get_or("folder", std::string());
				if (!FolderStr.empty()) LightActor->SetFolderPath(FName(NeoLuaStr::ToFString(FolderStr)));
				std::string LabelStr = P.get_or("label", std::string());
				if (!LabelStr.empty()) LightActor->SetActorLabel(NeoLuaStr::ToFString(LabelStr));

				Session.Log(FString::Printf(TEXT("[OK] add(\"light\", \"%s\") -> %s"),
					*FLightType, *LightActor->GetActorLabel()));
				return ActorToTable(Lua, LightActor);
			}

			// ---- add("landscape", {size, scale?, material?, noise?, flat_height?}) ----
			if (FType.Equals(TEXT("landscape"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"landscape\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();
				int32 Size = P.get_or("size", 505);

				// Validate: size must be (N * Q + 1) for valid landscape
				// Common: 127, 253, 505, 1009, 2017, 4033, 8129
				// Engine hard limit: 8191 vertices per side (256 components max)
				if (Size < 2) { Session.Log(TEXT("[FAIL] add(\"landscape\") -> size must be >= 2")); return sol::lua_nil; }
				if (Size > 8191) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"landscape\") -> size %d exceeds engine max 8191. For larger worlds, create multiple landscapes or use World Partition streaming proxies"), Size)); return sol::lua_nil; }

				FVector Scale(100.0, 100.0, 100.0);
				if (auto ST = P.get<sol::optional<sol::table>>("scale")) Scale = TableToVector(ST.value());
				if (!FMath::IsFinite(Scale.X) || !FMath::IsFinite(Scale.Y) || !FMath::IsFinite(Scale.Z)
					|| Scale.X <= SMALL_NUMBER || Scale.Y <= SMALL_NUMBER || Scale.Z <= SMALL_NUMBER)
				{
					Session.Log(TEXT("[FAIL] add(\"landscape\") -> scale components must be finite and greater than zero"));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddLandscape", "Level Design: Add Landscape"));

				int32 Width = Size;
				int32 Height = Size;
				// Public landscape heights are always world-space centimeters, matching
				// sculpt() and get_heightmap(). LandscapeDataAccess consumes local height
				// units, so account for the actor's Z scale exactly once at this boundary.
				double FlatHeight = P.get_or("flat_height", 0.0);
				double LocalFlatHeight = FlatHeight / Scale.Z;
				bool bHasNoise = P.get<sol::optional<sol::table>>("noise").has_value();
				bool bHasCustomHeight = bHasNoise || FlatHeight != 0.0;

				// Only generate height data if noise or non-zero flat_height requested
				// Otherwise Import() creates a flat landscape at mid-height (much faster)
				TArray<uint16> HeightData;
				if (bHasCustomHeight)
				{
					HeightData.SetNum(Width * Height);
					if (bHasNoise)
					{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
						sol::table N = P.get<sol::table>("noise");
						double Amplitude = N.get_or("amplitude", 5000.0);
						double Frequency = N.get_or("frequency", 0.005);
						int32 Octaves = N.get_or("octaves", 4);
						double Seed = N.get_or("seed", 0.0);
						double Lacunarity = N.get_or("lacunarity", 2.0);
						double Gain = N.get_or("gain", 0.5);
						std::string NoiseMode = N.get_or("mode", std::string("standard"));

						// Convert amplitude from world units to local height units
						// GetTexHeight expects local units where full range is ±256 (LANDSCAPE_INV_ZSCALE=128)
						// User specifies world units (e.g., 5000 = 50m at Z scale 100)
						// Local = World / ZScale
						double LocalAmplitude = Amplitude / Scale.Z;

						UE::Geometry::EFBMMode FBMMode = UE::Geometry::EFBMMode::Standard;
						if (NoiseMode == "turbulent") FBMMode = UE::Geometry::EFBMMode::Turbulent;
						else if (NoiseMode == "ridge") FBMMode = UE::Geometry::EFBMMode::Ridge;

						for (int32 Y = 0; Y < Height; ++Y)
						{
							for (int32 X = 0; X < Width; ++X)
							{
								double NoiseVal = UE::Geometry::FractalBrownianMotionNoise<double>(
									FBMMode,
									static_cast<uint32>(Octaves),
									FVector2d((X + Seed) * Frequency, (Y + Seed) * Frequency),
									Lacunarity,
									Gain,
									0.0, // Smoothness
									1.0  // Gamma
								);
								double Total = NoiseVal * LocalAmplitude + LocalFlatHeight;
								HeightData[Y * Width + X] = LandscapeDataAccess::GetTexHeight(static_cast<float>(Total));
							}
						}
#else
						Session.Log(TEXT("[FAIL] create_landscape noise requires UE 5.6+"));
						uint16 BaseHeight = LandscapeDataAccess::GetTexHeight(static_cast<float>(LocalFlatHeight));
						for (int32 I = 0; I < HeightData.Num(); ++I)
							HeightData[I] = BaseHeight;
#endif
					}
					else
					{
						uint16 BaseHeight = LandscapeDataAccess::GetTexHeight(static_cast<float>(LocalFlatHeight));
						for (int32 I = 0; I < HeightData.Num(); ++I)
							HeightData[I] = BaseHeight;
					}
				}

				// Auto-choose optimal component sizes for the given resolution
				int32 QuadsPerSection = 63;
				int32 SectionsPerComponent = 1;
				FIntPoint ComponentCount(0, 0);
				FLandscapeImportHelper::ChooseBestComponentSizeForImport(Width, Height, QuadsPerSection, SectionsPerComponent, ComponentCount);
				int32 ComponentCountX = ComponentCount.X;
				int32 ComponentCountY = ComponentCount.Y;

				// Adjust size to fit exactly
				int32 ActualWidth = ComponentCountX * QuadsPerSection * SectionsPerComponent + 1;
				int32 ActualHeight = ComponentCountY * QuadsPerSection * SectionsPerComponent + 1;
				if (ActualWidth > 8191 || ActualHeight > 8191)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"landscape\") -> resampled size %dx%d exceeds 8191 vertex limit"), ActualWidth, ActualHeight));
					return sol::lua_nil;
				}
				if (ActualWidth != Width || ActualHeight != Height)
				{
					// Resample height data to fit
					TArray<uint16> Resampled;
					Resampled.SetNum(ActualWidth * ActualHeight);
					for (int32 Y = 0; Y < ActualHeight; ++Y)
					{
						for (int32 X = 0; X < ActualWidth; ++X)
						{
							int32 SrcX = FMath::Min(X * (Width - 1) / FMath::Max(1, ActualWidth - 1), Width - 1);
							int32 SrcY = FMath::Min(Y * (Height - 1) / FMath::Max(1, ActualHeight - 1), Height - 1);
							Resampled[Y * ActualWidth + X] = HeightData[SrcY * Width + SrcX];
						}
					}
					HeightData = MoveTemp(Resampled);
					Width = ActualWidth;
					Height = ActualHeight;
				}

				// Spawn landscape actor
				FVector Location = FVector::ZeroVector;
				if (auto LT = P.get<sol::optional<sol::table>>("location")) Location = TableToVector(LT.value());
				ALandscape* Landscape = W->SpawnActor<ALandscape>(Location, FRotator::ZeroRotator);
				if (!Landscape) { Session.Log(TEXT("[FAIL] add(\"landscape\") -> spawn failed")); return sol::lua_nil; }

				Landscape->SetActorScale3D(Scale);

				// Import through the engine's native layer initialization path. Supplying
				// custom height data here lets ALandscape::Import create the default edit
				// layer, populate its textures, update their resources, and request the
				// content merge as one lifecycle. A separate immediate SetHeightData call
				// can race final readback and intermittently leave a zero-height surface.
				FGuid LandscapeGuid = FGuid::NewGuid();
				TMap<FGuid, TArray<uint16>> HeightDataPerLayers;
				if (bHasCustomHeight)
				{
					HeightDataPerLayers.Add(FGuid(), HeightData);
				}
				else
				{
					HeightDataPerLayers.Add(FGuid(), TArray<uint16>()); // empty = flat at mid-height
				}

				TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayerDataPerLayers;
				MaterialLayerDataPerLayers.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

				// Auto lighting LOD (engine pattern: prevents lightmass crash)
				Landscape->StaticLightingLOD = FMath::DivideAndRoundUp(
					FMath::CeilLogTwo((Width * Height) / (2048 * 2048) + 1), (uint32)2);

				Landscape->Import(
					LandscapeGuid,
					0, 0, Width - 1, Height - 1,
					SectionsPerComponent, QuadsPerSection,
					HeightDataPerLayers, nullptr,
					MaterialLayerDataPerLayers, ELandscapeImportAlphamapType::Additive,
					TArrayView<const FLandscapeLayer>()
				);

				// Make the engine-imported edit layer immediately visible to public
				// readback, collision, save, and viewport consumers.
				if (ULandscapeInfo* Info = Landscape->GetLandscapeInfo())
				{
					Info->ForceLayersFullUpdate();
				}

				// Note: Import() internally calls CreateLandscapeInfo() + RegisterAllComponents()

				// Apply material
				std::string MatStr = P.get_or("material", std::string());
				if (!MatStr.empty())
				{
					UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFString(MatStr));
					if (Mat) SetLandscapeMaterialChecked(Landscape, Mat);
				}

				std::string FolderStr = P.get_or("folder", std::string());
				if (!FolderStr.empty()) Landscape->SetFolderPath(FName(NeoLuaStr::ToFString(FolderStr)));
				std::string LabelStr = P.get_or("label", std::string());
				if (!LabelStr.empty()) Landscape->SetActorLabel(NeoLuaStr::ToFString(LabelStr));

				Session.Log(FString::Printf(TEXT("[OK] add(\"landscape\") -> %dx%d, %d components"),
					Width, Height, ComponentCountX * ComponentCountY));
				return ActorToTable(Lua, Landscape);
			}

			// ---- add("instances", {mesh=..., transforms=[{location,rotation?,scale?}]}) ----
			if (FType.Equals(TEXT("instances"), ESearchCase::IgnoreCase))
			{
                auto Fail=[&](const FString& Error)->sol::object{Session.Log(FString::Printf(TEXT("[FAIL] add(\"instances\") -> %s"),*Error));return sol::lua_nil;};
                if(!Params.has_value())return Fail(TEXT("params required"));
                const sol::table P=Params.value();
                FString MeshPath,Label,Folder;
                for(const auto& KV:P){if(KV.first.get_type()!=sol::type::string)return Fail(TEXT("parameter keys must be strings"));const auto K=KV.first.as<std::string>();if(K!="mesh"&&K!="transforms"&&K!="label"&&K!="folder")return Fail(TEXT("unknown instances parameter"));}
                auto String=[&](const char* Key,FString& Out){const sol::object V=P[Key];if(!V.valid()||V==sol::lua_nil)return true;if(V.get_type()!=sol::type::string)return false;const auto Text=V.as<std::string>();if(Text.size()>1024||Text.find('\0')!=std::string::npos)return false;Out=NeoLuaStr::ToFString(Text);return true;};
                if(!String("mesh",MeshPath)||MeshPath.IsEmpty()||!String("label",Label)||!String("folder",Folder))return Fail(TEXT("mesh required; mesh/label/folder must be strings up to 1024 bytes without NUL"));
                TArray<FTransform> Transforms;FString Error;
                if(!ParseLevelInstanceTransforms(P["transforms"],Transforms,Error))return Fail(Error);
                auto* Mesh=NeoLuaAsset::Resolve<UStaticMesh>(MeshPath);
                if(!Mesh)return Fail(TEXT("static mesh not found"));
                auto* Actor=CreateLevelInstances(W,Mesh,Transforms,Label,Folder,Session,Error);
                if(!Actor)return Fail(Error);
                sol::table R=ActorToTable(Lua,Actor);R["actor_path"]=TCHAR_TO_UTF8(*Actor->GetPathName());R["component_path"]=TCHAR_TO_UTF8(*Actor->GetRootComponent()->GetPathName());R["instance_count"]=Transforms.Num();
                Session.Log(FString::Printf(TEXT("[OK] add(\"instances\") -> %d ordered instances, actor %s"),Transforms.Num(),*Actor->GetPathName()));return R;
			}

			// ---- add("foliage", {foliage_type?=..., mesh?=..., transforms=[...], replace_existing?=false}) ----
			if (FType.Equals(TEXT("foliage"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"foliage\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				std::string FoliageTypePath = P.get_or("foliage_type", std::string());
				std::string MeshPath = P.get_or("mesh", std::string());
				if (FoliageTypePath.empty() && MeshPath.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"foliage\") -> foliage_type or mesh required"));
					return sol::lua_nil;
				}

				UFoliageType_InstancedStaticMesh* AssetFoliageType = nullptr;
				if (!FoliageTypePath.empty())
				{
					AssetFoliageType = NeoLuaAsset::Resolve<UFoliageType_InstancedStaticMesh>(
						NeoLuaStr::ToFString(FoliageTypePath));
					if (!AssetFoliageType || !AssetFoliageType->IsAsset())
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] add(\"foliage\") -> saved instanced-static-mesh FoliageType '%s' not found"),
							UTF8_TO_TCHAR(FoliageTypePath.c_str())));
						return sol::lua_nil;
					}
				}

				UStaticMesh* Mesh = nullptr;
				if (!MeshPath.empty())
				{
					Mesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFString(MeshPath));
					if (!Mesh)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"foliage\") -> mesh '%s' not found"),
							UTF8_TO_TCHAR(MeshPath.c_str())));
						return sol::lua_nil;
					}
				}
				if (AssetFoliageType)
				{
					if (!AssetFoliageType->Mesh)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"foliage\") -> FoliageType '%s' has no mesh"),
							UTF8_TO_TCHAR(FoliageTypePath.c_str())));
						return sol::lua_nil;
					}
					if (Mesh && AssetFoliageType->Mesh != Mesh)
					{
						Session.Log(TEXT("[FAIL] add(\"foliage\") -> foliage_type mesh does not match mesh"));
						return sol::lua_nil;
					}
					Mesh = AssetFoliageType->Mesh;
					MeshPath = TCHAR_TO_UTF8(*Mesh->GetPathName());
				}
				else if (W->IsPartitionedWorld())
				{
					Session.Log(TEXT("[FAIL] add(\"foliage\") -> partitioned worlds require a saved foliage_type asset"));
					return sol::lua_nil;
				}

				sol::optional<sol::table> TransformsOpt = P.get<sol::optional<sol::table>>("transforms");
				if (!TransformsOpt.has_value()) { Session.Log(TEXT("[FAIL] add(\"foliage\") -> transforms array required")); return sol::lua_nil; }

				TArray<FTransform> Transforms;
				for (auto& Pair : TransformsOpt.value())
				{
					if (!Pair.second.is<sol::table>()) continue;
					sol::table T = Pair.second.as<sol::table>();
					FVector Loc = FVector::ZeroVector;
					FRotator Rot = FRotator::ZeroRotator;
					FVector Scl = FVector::OneVector;
					if (auto LT = T.get<sol::optional<sol::table>>("location")) Loc = TableToVector(LT.value());
					else { Loc.X = T.get_or("x", 0.0); Loc.Y = T.get_or("y", 0.0); Loc.Z = T.get_or("z", 0.0); }
					if (auto RT = T.get<sol::optional<sol::table>>("rotation")) Rot = TableToRotator(RT.value());
					if (auto ST = T.get<sol::optional<sol::table>>("scale")) Scl = TableToVector(ST.value());
					Transforms.Add(FTransform(Rot, Loc, Scl));
				}

				if (Transforms.Num() == 0) { Session.Log(TEXT("[FAIL] add(\"foliage\") -> no valid transforms")); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddFoliage", "Level Design: Add Foliage"));

				UFoliageType_InstancedStaticMesh* TemplateType = AssetFoliageType;
				if (!TemplateType)
				{
					TemplateType = NewObject<UFoliageType_InstancedStaticMesh>(GetTransientPackage());
					TemplateType->Mesh = Mesh;
				}

				TArray<FFoliageInstance> Instances;
				Instances.Reserve(Transforms.Num());
				for (const FTransform& Xform : Transforms)
				{
					FFoliageInstance Inst;
					Inst.Location = Xform.GetLocation();
					Inst.Rotation = Xform.Rotator();
					Inst.DrawScale3D = FVector3f(Xform.GetScale3D());
					Instances.Add(Inst);
				}

				// UE's foliage editor routes every instance through the actor-partition
				// subsystem. A World Partition placement can span multiple foliage
				// actors, while GetInstancedFoliageActorForCurrentLevel emits an ensure
				// in that mode and silently collapses the spatial routing.
				struct FFoliagePlacementBatch
				{
					AInstancedFoliageActor* IFA = nullptr;
					TArray<FFoliageInstance> Instances;
				};
				TArray<FFoliagePlacementBatch> Batches;
				ULevel* LevelHint = W->IsPartitionedWorld() ? nullptr : W->GetCurrentLevel();
				for (const FFoliageInstance& Inst : Instances)
				{
					AInstancedFoliageActor* IFA =
						AInstancedFoliageActor::Get(W, true, LevelHint, Inst.Location);
					if (!IFA)
					{
						Session.Log(TEXT("[FAIL] add(\"foliage\") -> engine could not route a foliage actor for an instance"));
						return sol::lua_nil;
					}

					FFoliagePlacementBatch* Batch = Batches.FindByPredicate(
						[IFA](const FFoliagePlacementBatch& Candidate) { return Candidate.IFA == IFA; });
					if (!Batch)
					{
						FFoliagePlacementBatch& Added = Batches.AddDefaulted_GetRef();
						Added.IFA = IFA;
						Batch = &Added;
					}
					Batch->Instances.Add(Inst);
				}

				int32 ReplacedCount = 0;
				if (P.get_or("replace_existing", false))
				{
					for (TActorIterator<AInstancedFoliageActor> It(W); It; ++It)
					{
						AInstancedFoliageActor* ExistingIFA = *It;
						ExistingIFA->Modify();
						ExistingIFA->ForEachFoliageInfo([&](UFoliageType* FT, FFoliageInfo& Info) -> bool
						{
							UFoliageType_InstancedStaticMesh* FTISM =
								Cast<UFoliageType_InstancedStaticMesh>(FT);
							const bool bMatches = AssetFoliageType
								? FT == AssetFoliageType
								: FTISM && FTISM->Mesh == Mesh;
							if (!bMatches || Info.Instances.Num() == 0) return true;

							TArray<int32> AllIndices;
							AllIndices.Reserve(Info.Instances.Num());
							for (int32 Index = 0; Index < Info.Instances.Num(); ++Index) AllIndices.Add(Index);
							ReplacedCount += AllIndices.Num();
							Info.RemoveInstances(AllIndices, true);
							return true;
						});
					}
				}

				UFoliageType* FirstRegisteredType = nullptr;
				int32 TotalCount = 0;
				for (FFoliagePlacementBatch& Batch : Batches)
				{
					Batch.IFA->Modify();

					// Reuse an existing actor-owned local type for mesh-only placement.
					// Saved FoliageType assets are shared across every spatial IFA.
					UFoliageType* TypeForActor = AssetFoliageType;
					if (!TypeForActor)
					{
						Batch.IFA->ForEachFoliageInfo([&](UFoliageType* FT, FFoliageInfo&) -> bool
						{
							if (UFoliageType_InstancedStaticMesh* FTISM =
								Cast<UFoliageType_InstancedStaticMesh>(FT))
							{
								if (FTISM->Mesh == Mesh)
								{
									TypeForActor = FT;
									return false;
								}
							}
							return true;
						});
					}
					if (!TypeForActor) TypeForActor = TemplateType;

					FFoliageInfo* Info = nullptr;
					UFoliageType* RegisteredType = Batch.IFA->AddFoliageType(TypeForActor, &Info);
					if (!RegisteredType || !Info)
					{
						Session.Log(TEXT("[FAIL] add(\"foliage\") -> engine failed to register foliage type"));
						return sol::lua_nil;
					}
					if (!FirstRegisteredType) FirstRegisteredType = RegisteredType;

					TArray<const FFoliageInstance*> InstancePtrs;
					InstancePtrs.Reserve(Batch.Instances.Num());
					for (const FFoliageInstance& Inst : Batch.Instances) InstancePtrs.Add(&Inst);
					Info->AddInstances(RegisteredType, InstancePtrs);
					if (!Info->IsInitialized())
					{
						Session.Log(TEXT("[FAIL] add(\"foliage\") -> engine failed to initialize foliage component"));
						return sol::lua_nil;
					}
					Info->Refresh(false, true);
				}

				for (TActorIterator<AInstancedFoliageActor> It(W); It; ++It)
				{
					(*It)->ForEachFoliageInfo([&](UFoliageType* FT, FFoliageInfo& Info) -> bool
					{
						UFoliageType_InstancedStaticMesh* FTISM =
							Cast<UFoliageType_InstancedStaticMesh>(FT);
						const bool bMatches = AssetFoliageType
							? FT == AssetFoliageType
							: FTISM && FTISM->Mesh == Mesh;
						if (bMatches) TotalCount += Info.Instances.Num();
						return true;
					});
				}

				Session.Log(FString::Printf(
					TEXT("[OK] add(\"foliage\") -> %d instances of %s via %s across %d foliage actor(s) (replaced=%d, total=%d)"),
					Transforms.Num(), UTF8_TO_TCHAR(MeshPath.c_str()),
					FirstRegisteredType ? *FirstRegisteredType->GetPathName() : TEXT("<none>"),
					Batches.Num(), ReplacedCount, TotalCount));

				sol::table R = Lua.create_table();
				R["mesh"] = MeshPath;
				R["foliage_type"] = FirstRegisteredType
					? TCHAR_TO_UTF8(*FirstRegisteredType->GetPathName()) : "";
				R["is_asset"] = FirstRegisteredType && FirstRegisteredType->IsAsset();
				R["count"] = Transforms.Num();
				R["replaced_count"] = ReplacedCount;
				R["total_count"] = TotalCount;
				R["foliage_actor_count"] = Batches.Num();
				return R;
			}

			// ---- add("spline", {actor, component?, points, closed?, coordinate_space?}) ----
			if (FType.Equals(TEXT("spline"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"spline\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string ActorName = P.get_or("actor", std::string());
				if (ActorName.empty()) { Session.Log(TEXT("[FAIL] add(\"spline\") -> actor required")); return sol::lua_nil; }

				AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(ActorName));
				if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"spline\") -> actor '%s' not found"), UTF8_TO_TCHAR(ActorName.c_str()))); return sol::lua_nil; }

				const FString ComponentName = NeoLuaStr::ToFString(
					P.get_or("component", std::string()));
				USplineComponent* Spline = FindSplineComponent(Actor, ComponentName);
				if (!Spline) { Session.Log(TEXT("[FAIL] add(\"spline\") -> no SplineComponent found")); return sol::lua_nil; }

				sol::optional<sol::table> PointsOpt = P.get<sol::optional<sol::table>>("points");
				if (!PointsOpt.has_value()) { Session.Log(TEXT("[FAIL] add(\"spline\") -> points array required")); return sol::lua_nil; }

				const FString CoordinateText = NeoLuaStr::ToFString(
					P.get_or("coordinate_space", std::string("world")));
				ESplineCoordinateSpace::Type CoordinateSpace = ESplineCoordinateSpace::World;
				if (CoordinateText.Equals(TEXT("local"), ESearchCase::IgnoreCase))
					CoordinateSpace = ESplineCoordinateSpace::Local;
				else if (!CoordinateText.Equals(TEXT("world"), ESearchCase::IgnoreCase))
				{
					Session.Log(TEXT("[FAIL] add(\"spline\") -> coordinate_space must be world or local"));
					return sol::lua_nil;
				}

				struct FSplinePointSpec
				{
					FVector Location = FVector::ZeroVector;
					TOptional<FVector> ArriveTangent;
					TOptional<FVector> LeaveTangent;
					TOptional<FRotator> Rotation;
					TOptional<double> Roll;
					TOptional<FVector> Scale;
					TOptional<ESplinePointType::Type> Type;
				};
				TArray<FSplinePointSpec> PointSpecs;
				for (auto& Pair : PointsOpt.value())
				{
					if (!Pair.second.is<sol::table>()) continue;
					sol::table PT = Pair.second.as<sol::table>();
					FSplinePointSpec& Spec = PointSpecs.AddDefaulted_GetRef();
					if (auto Location = PT.get<sol::optional<sol::table>>("location"))
						Spec.Location = TableToVector(Location.value());
					else
						Spec.Location = TableToVector(PT);

					if (auto Tangent = PT.get<sol::optional<sol::table>>("tangent"))
					{
						const FVector Value = TableToVector(Tangent.value());
						Spec.ArriveTangent = Value;
						Spec.LeaveTangent = Value;
					}
					if (auto Tangent = PT.get<sol::optional<sol::table>>("arrive_tangent"))
						Spec.ArriveTangent = TableToVector(Tangent.value());
					if (auto Tangent = PT.get<sol::optional<sol::table>>("leave_tangent"))
						Spec.LeaveTangent = TableToVector(Tangent.value());
					if (auto Rotation = PT.get<sol::optional<sol::table>>("rotation"))
						Spec.Rotation = TableToRotator(Rotation.value());
					if (auto Roll = PT.get<sol::optional<double>>("roll"))
						Spec.Roll = Roll.value();
					if (auto Scale = PT.get<sol::optional<sol::table>>("scale"))
						Spec.Scale = TableToVector(Scale.value());
					if (auto PointType = PT.get<sol::optional<std::string>>("type"))
					{
						ESplinePointType::Type ParsedType = ESplinePointType::Curve;
						if (!TryParseSplinePointType(
							NeoLuaStr::ToFStringOpt(PointType), ParsedType))
						{
							Session.Log(FString::Printf(
								TEXT("[FAIL] add(\"spline\") -> invalid point type at index %d"),
								PointSpecs.Num() - 1));
							return sol::lua_nil;
						}
						Spec.Type = ParsedType;
					}
				}

				if (PointSpecs.Num() == 0) { Session.Log(TEXT("[FAIL] add(\"spline\") -> no valid points")); return sol::lua_nil; }

				TArray<FVector> Points;
				Points.Reserve(PointSpecs.Num());
				for (const FSplinePointSpec& Spec : PointSpecs)
					Points.Add(Spec.Location);

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDSetSpline", "Level Design: Set Spline Points"));
				Actor->Modify();
				Spline->Modify();
				Spline->SetOverrideConstructionScript(true);
				Spline->SetSplinePoints(Points, CoordinateSpace, false);

				bool bClosed = P.get_or("closed", false);
				Spline->SetClosedLoop(bClosed, false);
				for (int32 Index = 0; Index < PointSpecs.Num(); ++Index)
				{
					const FSplinePointSpec& Spec = PointSpecs[Index];
					if (Spec.Type.IsSet())
						Spline->SetSplinePointType(Index, Spec.Type.GetValue(), false);
					else if (Spec.ArriveTangent.IsSet() || Spec.LeaveTangent.IsSet())
						Spline->SetSplinePointType(Index, ESplinePointType::CurveCustomTangent, false);
				}
				// Native auto tangents and loop interpolation must exist before a roll-only
				// edit can preserve the tangent-derived pitch/yaw.
				Spline->UpdateSpline();

				for (int32 Index = 0; Index < PointSpecs.Num(); ++Index)
				{
					const FSplinePointSpec& Spec = PointSpecs[Index];
					if (Spec.Rotation.IsSet())
					{
						Spline->SetRotationAtSplinePoint(
							Index, Spec.Rotation.GetValue(), CoordinateSpace, false);
					}
					if (Spec.Scale.IsSet())
						Spline->SetScaleAtSplinePoint(Index, Spec.Scale.GetValue(), false);

					if (Spec.ArriveTangent.IsSet() || Spec.LeaveTangent.IsSet())
					{
						const FVector CurrentArrive = Spline->GetArriveTangentAtSplinePoint(
							Index, CoordinateSpace);
						const FVector CurrentLeave = Spline->GetLeaveTangentAtSplinePoint(
							Index, CoordinateSpace);
						Spline->SetTangentsAtSplinePoint(
							Index,
							Spec.ArriveTangent.Get(CurrentArrive),
							Spec.LeaveTangent.Get(CurrentLeave),
							CoordinateSpace,
							false);
					}
					else if (Spec.Type.IsSet())
					{
						// SetRotationAtSplinePoint intentionally rewrites the position
						// curve to user tangents. Restore an explicitly requested
						// auto/linear/clamped point mode after applying bank/rotation.
						Spline->SetSplinePointType(
							Index, Spec.Type.GetValue(), false);
					}
				}
				Spline->UpdateSpline();

				for (int32 Index = 0; Index < PointSpecs.Num(); ++Index)
				{
					const FSplinePointSpec& Spec = PointSpecs[Index];
					if (!Spec.Rotation.IsSet() && Spec.Roll.IsSet())
					{
						FRotator TangentRotation =
							Spline->GetRotationAtSplinePoint(Index, CoordinateSpace);
						TangentRotation.Roll = Spec.Roll.GetValue();
						// SetUpVectorAtSplinePoint writes only the rotation curve. Unlike
						// SetRotationAtSplinePoint it does not realign custom tangents or
						// rewrite the requested position-curve point type.
						Spline->SetUpVectorAtSplinePoint(
							Index,
							TangentRotation.RotateVector(FVector::UpVector),
							CoordinateSpace,
							false);
					}
				}
				Spline->UpdateSpline();
				Spline->MarkPackageDirty();
				Actor->MarkPackageDirty();

				Session.Log(FString::Printf(
					TEXT("[OK] add(\"spline\") -> %d points, %d segments on %s:%s"),
					Points.Num(), Spline->GetNumberOfSplineSegments(),
					*Actor->GetActorLabel(), *Spline->GetName()));

				sol::table R = Lua.create_table();
				R["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
				R["component"] = TCHAR_TO_UTF8(*Spline->GetName());
				R["point_count"] = Points.Num();
				R["segment_count"] = Spline->GetNumberOfSplineSegments();
				R["closed"] = bClosed;
				R["length"] = Spline->GetSplineLength();
				R["coordinate_space"] =
					CoordinateSpace == ESplineCoordinateSpace::World ? "world" : "local";
				return R;
			}

			// ---- add("spline_meshes", {actor, component?, mesh, material?, ...}) ----
			if (FType.Equals(TEXT("spline_meshes"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();
				const FString ActorName = NeoLuaStr::ToFString(
					P.get_or("actor", std::string()));
				if (ActorName.IsEmpty()) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> actor required")); return sol::lua_nil; }
				AActor* Actor = FindActorByNameOrLabel(W, ActorName);
				if (!Actor) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> actor not found")); return sol::lua_nil; }

				const FString ComponentName = NeoLuaStr::ToFString(
					P.get_or("component", std::string()));
				USplineComponent* Spline = FindSplineComponent(Actor, ComponentName);
				if (!Spline) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> no SplineComponent found")); return sol::lua_nil; }
				const int32 SegmentCount = Spline->GetNumberOfSplineSegments();
				if (SegmentCount <= 0)
				{
					Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> spline requires at least one segment"));
					return sol::lua_nil;
				}

				const FString MeshPath = NeoLuaStr::ToFString(
					P.get_or("mesh", std::string()));
				if (MeshPath.IsEmpty()) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> mesh required")); return sol::lua_nil; }
				UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(MeshPath);
				if (!Mesh) { Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> mesh not found")); return sol::lua_nil; }

				UMaterialInterface* Material = nullptr;
				if (auto MaterialPath = P.get<sol::optional<std::string>>("material"))
				{
					Material = NeoLuaAsset::Resolve<UMaterialInterface>(
						NeoLuaStr::ToFStringOpt(MaterialPath));
					if (!Material)
					{
						Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> material not found"));
						return sol::lua_nil;
					}
				}

				ESplineMeshAxis::Type ForwardAxis = ESplineMeshAxis::X;
				if (!TryParseSplineMeshAxis(
					NeoLuaStr::ToFString(P.get_or("forward_axis", std::string("x"))),
					ForwardAxis))
				{
					Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> forward_axis must be x, y, or z"));
					return sol::lua_nil;
				}
				FVector2D ScaleMultiplier(1.0, 1.0);
				if (auto Scale = P.get<sol::optional<sol::table>>("scale_multiplier"))
					ScaleMultiplier = TableToVector2D(Scale.value());

				FString Prefix = NeoLuaStr::ToFString(
					P.get_or("component_prefix", std::string("NeoStackSplineMesh")));
				for (int32 CharIndex = 0; CharIndex < Prefix.Len(); ++CharIndex)
				{
					if (!FChar::IsAlnum(Prefix[CharIndex]) && Prefix[CharIndex] != TEXT('_'))
						Prefix[CharIndex] = TEXT('_');
				}
				if (Prefix.IsEmpty()) Prefix = TEXT("NeoStackSplineMesh");

				const bool bCollision = P.get_or("collision", false);
				const bool bCastShadow = P.get_or("cast_shadow", true);
				const bool bAffectNavigation = P.get_or("affect_navigation", false);
				const FName OwnerTag(*FString::Printf(
					TEXT("NeoStackSplineMesh:%s"), *Spline->GetName()));
				const FString SegmentTagPrefix = TEXT("NeoStackSplineSegment:");
				USceneComponent* MeshParent = Actor->GetRootComponent();
				if (!MeshParent) MeshParent = Spline;
				const FTransform SplineRelativeToParent =
					Spline->GetComponentTransform().GetRelativeTransform(
						MeshParent->GetComponentTransform());

				TArray<USplineMeshComponent*> Existing;
				TInlineComponentArray<USplineMeshComponent*> SplineMeshes;
				Actor->GetComponents(SplineMeshes);
				for (USplineMeshComponent* Candidate : SplineMeshes)
				{
					if (Candidate && Candidate->ComponentHasTag(OwnerTag))
						Existing.Add(Candidate);
				}
				Existing.Sort([](const USplineMeshComponent& A, const USplineMeshComponent& B)
				{
					return A.GetName() < B.GetName();
				});

				const FScopedTransaction Tx(
					NSLOCTEXT("AIK", "LDSetSplineMeshes", "Level Design: Set Spline Meshes"));
				Actor->Modify();
				int32 CreatedCount = 0;
				int32 ReusedCount = 0;
				for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
				{
					USplineMeshComponent* SplineMesh = nullptr;
					if (Existing.IsValidIndex(SegmentIndex))
					{
						SplineMesh = Existing[SegmentIndex];
						SplineMesh->Modify();
						ReusedCount++;
					}
					else
					{
						const FName BaseName(*FString::Printf(
							TEXT("%s_%03d"), *Prefix, SegmentIndex));
						const FName UniqueName = MakeUniqueObjectName(
							Actor, USplineMeshComponent::StaticClass(), BaseName);
						SplineMesh = NewObject<USplineMeshComponent>(
							Actor, USplineMeshComponent::StaticClass(), UniqueName,
							RF_Transactional);
						if (!SplineMesh)
						{
							Session.Log(TEXT("[FAIL] add(\"spline_meshes\") -> component allocation failed"));
							return sol::lua_nil;
						}
						SplineMesh->OnComponentCreated();
						SplineMesh->SetupAttachment(MeshParent);
						Actor->AddInstanceComponent(SplineMesh);
						SplineMesh->RegisterComponent();
						CreatedCount++;
					}

					SplineMesh->ComponentTags.AddUnique(OwnerTag);
					SplineMesh->ComponentTags.RemoveAll([&SegmentTagPrefix](const FName& Tag)
					{
						return Tag.ToString().StartsWith(SegmentTagPrefix);
					});
					SplineMesh->ComponentTags.Add(FName(*FString::Printf(
						TEXT("%s%d"), *SegmentTagPrefix, SegmentIndex)));
					SplineMesh->AttachToComponent(
						MeshParent, FAttachmentTransformRules::KeepRelativeTransform);
					SplineMesh->SetRelativeTransform(SplineRelativeToParent);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
					SplineMesh->SetMobility(Spline->GetMobility());
#else
					SplineMesh->SetMobility(Spline->Mobility);
#endif
					SplineMesh->SetStaticMesh(Mesh);
					if (Material) SplineMesh->SetMaterial(0, Material);
					SplineMesh->SetForwardAxis(ForwardAxis, false);
					SplineMesh->SetCollisionEnabled(
						bCollision ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
					SplineMesh->SetCanEverAffectNavigation(bAffectNavigation);
					SplineMesh->SetCastShadow(bCastShadow);

					const int32 StartPoint = SegmentIndex;
					const int32 EndPoint = (SegmentIndex + 1) % Spline->GetNumberOfSplinePoints();
					const FVector StartPosition = Spline->GetLocationAtSplinePoint(
						StartPoint, ESplineCoordinateSpace::Local);
					const FVector StartTangent = Spline->GetLeaveTangentAtSplinePoint(
						StartPoint, ESplineCoordinateSpace::Local);
					const FVector EndPosition = Spline->GetLocationAtSplinePoint(
						EndPoint, ESplineCoordinateSpace::Local);
					const FVector EndTangent = Spline->GetArriveTangentAtSplinePoint(
						EndPoint, ESplineCoordinateSpace::Local);
					const float StartInputKey = static_cast<float>(SegmentIndex);
					const float EndInputKey = static_cast<float>(SegmentIndex + 1);
					SplineMesh->SetStartScale(
						SplineScaleToMeshScale(
							Spline->GetScaleAtSplineInputKey(StartInputKey), ForwardAxis)
							* ScaleMultiplier,
						false);
					SplineMesh->SetEndScale(
						SplineScaleToMeshScale(
							Spline->GetScaleAtSplineInputKey(EndInputKey), ForwardAxis)
							* ScaleMultiplier,
						false);
					SplineMesh->SetStartRollDegrees(
						Spline->GetRollAtSplineInputKey(
							StartInputKey, ESplineCoordinateSpace::Local),
						false);
					SplineMesh->SetEndRollDegrees(
						Spline->GetRollAtSplineInputKey(
							EndInputKey, ESplineCoordinateSpace::Local),
						false);
					SplineMesh->SetStartAndEnd(
						StartPosition, StartTangent, EndPosition, EndTangent, false);
					SplineMesh->UpdateMesh();
				}

				int32 RemovedCount = 0;
				for (int32 ExistingIndex = SegmentCount; ExistingIndex < Existing.Num(); ++ExistingIndex)
				{
					if (USplineMeshComponent* Extra = Existing[ExistingIndex])
					{
						Extra->Modify();
						Extra->DestroyComponent();
						RemovedCount++;
					}
				}
				Actor->MarkPackageDirty();

				Session.Log(FString::Printf(
					TEXT("[OK] add(\"spline_meshes\") -> %d segment(s) on %s:%s (created=%d, reused=%d, removed=%d)"),
					SegmentCount, *Actor->GetActorLabel(), *Spline->GetName(),
					CreatedCount, ReusedCount, RemovedCount));
				sol::table R = Lua.create_table();
				R["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
				R["component"] = TCHAR_TO_UTF8(*Spline->GetName());
				R["mesh"] = TCHAR_TO_UTF8(*Mesh->GetPathName());
				R["segment_count"] = SegmentCount;
				R["created_count"] = CreatedCount;
				R["reused_count"] = ReusedCount;
				R["removed_count"] = RemovedCount;
				R["forward_axis"] = TCHAR_TO_UTF8(SplineMeshAxisName(ForwardAxis));
				return R;
			}

			// ---- add("landscape_spline", {landscape?, points=[{x,y,z},...], width?, falloff?, layer?}) ----
			if (FType.Equals(TEXT("landscape_spline"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"landscape_spline\") -> {points=...} required")); return sol::lua_nil; }
				sol::table P = Params.value();

				int32 LandscapeIndex = P.get_or("landscape", 0);
				ALandscapeProxy* Target = FindLandscapeByIndex(W, LandscapeIndex);
				if (!Target) { Session.Log(TEXT("[FAIL] add(\"landscape_spline\") -> landscape not found")); return sol::lua_nil; }

				sol::optional<sol::table> PointsOpt = P.get<sol::optional<sol::table>>("points");
				if (!PointsOpt.has_value()) { Session.Log(TEXT("[FAIL] add(\"landscape_spline\") -> points array required")); return sol::lua_nil; }
				sol::table PointsTable = PointsOpt.value();

				TArray<FVector> Points;
				for (auto& KV : PointsTable)
				{
					if (KV.second.is<sol::table>())
						Points.Add(TableToVector(KV.second.as<sol::table>()));
				}
				if (Points.Num() < 2) { Session.Log(TEXT("[FAIL] add(\"landscape_spline\") -> at least 2 points required")); return sol::lua_nil; }

				float SplineWidth = static_cast<float>(P.get_or("width", 500.0));
				float SideFalloff = static_cast<float>(P.get_or("falloff", 200.0));
				std::string LayerStr = P.get_or("layer", std::string());

				ULandscapeSplinesComponent* Splines = Target->GetSplinesComponent();
				if (!Splines)
				{
					// Create a new splines component if none exists
					Splines = NewObject<ULandscapeSplinesComponent>(Target, NAME_None, RF_Transactional);
					Splines->AttachToComponent(Target->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
					Splines->RegisterComponent();
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddLandSpline", "Level Design: Add Landscape Spline"));
				Splines->Modify();

				// Create control points
				TArray<ULandscapeSplineControlPoint*> CPs;
				FTransform LandscapeToWorld = Target->LandscapeActorToWorld();
				FTransform WorldToLandscape = LandscapeToWorld.Inverse();

				for (const FVector& Pt : Points)
				{
					ULandscapeSplineControlPoint* CP = NewObject<ULandscapeSplineControlPoint>(
						Splines, NAME_None, RF_Transactional | RF_TextExportTransient);
					CP->Location = WorldToLandscape.TransformPosition(Pt);
					CP->Width = SplineWidth;
					CP->SideFalloff = SideFalloff;
#if WITH_EDITORONLY_DATA
					if (!LayerStr.empty()) CP->LayerName = FName(NeoLuaStr::ToFString(LayerStr));
#endif
					Splines->GetControlPoints().Add(CP);
					CPs.Add(CP);
				}

				// Create segments connecting consecutive control points
				for (int32 I = 0; I < CPs.Num() - 1; ++I)
				{
					ULandscapeSplineSegment* Seg = NewObject<ULandscapeSplineSegment>(
						Splines, NAME_None, RF_Transactional | RF_TextExportTransient);
					Seg->Connections[0].ControlPoint = CPs[I];
					Seg->Connections[0].TangentLen = SplineWidth;
					Seg->Connections[1].ControlPoint = CPs[I + 1];
					Seg->Connections[1].TangentLen = SplineWidth;

					// Register connections on control points
					CPs[I]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 0));
					CPs[I + 1]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 1));

					Splines->GetSegments().Add(Seg);
				}

				Splines->RebuildAllSplines();
				Splines->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] add(\"landscape_spline\") -> %d control points, %d segments"),
					CPs.Num(), CPs.Num() - 1));

				sol::table R = Lua.create_table();
				R["points"] = CPs.Num();
				R["segments"] = CPs.Num() - 1;
				return R;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type (actor|landscape|foliage|instances|folder|light|spline|landscape_spline)"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// remove(type, id)
		// ================================================================
		LevelObj.set_function("remove", [&Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] remove -> no editor world")); return sol::lua_nil; }

			// ---- remove("actor", "Name") ----
			if (FType.Equals(TEXT("actor"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>()) { Session.Log(TEXT("[FAIL] remove(\"actor\") -> name/label string required")); return sol::lua_nil; }
				FString ActorId = NeoLuaStr::ToFString(Id.as<std::string>());

				AActor* Actor = FindActorByNameOrLabel(W, ActorId);
				if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"actor\", \"%s\") -> not found"), *ActorId)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDRemoveActor", "Level Design: Remove Actor"));

				UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
				if (ActorSub && ActorSub->DestroyActor(Actor))
				{
					Session.Log(FString::Printf(TEXT("[OK] remove(\"actor\", \"%s\")"), *ActorId));
					return sol::make_object(Lua, true);
				}
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"actor\", \"%s\") -> destroy failed. Ensure the actor exists in the current editor world, is not locked, and is not referenced by an active transaction."), *ActorId));
				return sol::lua_nil;
			}

			// ---- remove("folder", "path") ----
			if (FType.Equals(TEXT("folder"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>()) { Session.Log(TEXT("[FAIL] remove(\"folder\") -> path string required")); return sol::lua_nil; }
				FString FolderPath = NeoLuaStr::ToFString(Id.as<std::string>());
				FFolder WorldRoot = FFolder::GetWorldRootFolder(W);
				FFolder FolderToDelete(WorldRoot.GetRootObject(), ::FName(*FolderPath));
				if (!FActorFolders::Get().ContainsFolder(*W, FolderToDelete))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"folder\", \"%s\") -> folder not found"), *FolderPath));
					return sol::lua_nil;
				}
				FActorFolders::Get().DeleteFolder(*W, FolderToDelete);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"folder\", \"%s\")"), *FolderPath));
				return sol::make_object(Lua, true);
			}

			// ---- remove("foliage", {foliage_type?=..., mesh?=..., remove_type?=false}) ----
			if (FType.Equals(TEXT("foliage"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<sol::table>()) { Session.Log(TEXT("[FAIL] remove(\"foliage\") -> params required")); return sol::lua_nil; }
				sol::table P = Id.as<sol::table>();
				std::string FoliageTypePath = P.get_or("foliage_type", std::string());
				std::string MeshPath = P.get_or("mesh", std::string());
				if (FoliageTypePath.empty() && MeshPath.empty())
				{
					Session.Log(TEXT("[FAIL] remove(\"foliage\") -> foliage_type or mesh required"));
					return sol::lua_nil;
				}

				UFoliageType_InstancedStaticMesh* RequestedType = nullptr;
				if (!FoliageTypePath.empty())
				{
					RequestedType = NeoLuaAsset::Resolve<UFoliageType_InstancedStaticMesh>(
						NeoLuaStr::ToFString(FoliageTypePath));
					if (!RequestedType)
					{
						Session.Log(TEXT("[FAIL] remove(\"foliage\") -> foliage_type not found"));
						return sol::lua_nil;
					}
				}

				UStaticMesh* Mesh = nullptr;
				if (!MeshPath.empty())
				{
					Mesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFString(MeshPath));
					if (!Mesh) { Session.Log(TEXT("[FAIL] remove(\"foliage\") -> mesh not found")); return sol::lua_nil; }
				}

				bool bRemoved = false;
				int32 RemovedCount = 0;
				int32 RemovedTypeCount = 0;
				const bool bRemoveType = P.get_or("remove_type", false);
				for (TActorIterator<AInstancedFoliageActor> It(W); It; ++It)
				{
					AInstancedFoliageActor* IFA = *It;
					TArray<UFoliageType*> TypesToRemove;
					IFA->ForEachFoliageInfo([&](UFoliageType* FT, FFoliageInfo& Info) -> bool
					{
						if (UFoliageType_InstancedStaticMesh* FTISM =
							Cast<UFoliageType_InstancedStaticMesh>(FT))
						{
							if ((!RequestedType || FT == RequestedType) && (!Mesh || FTISM->Mesh == Mesh))
							{
								IFA->Modify();
								TArray<int32> AllIndices;
								AllIndices.Reserve(Info.Instances.Num());
								for (int32 i = 0; i < Info.Instances.Num(); ++i)
									AllIndices.Add(i);
								if (AllIndices.Num() > 0)
									Info.RemoveInstances(AllIndices, true);
								RemovedCount += AllIndices.Num();
								if (bRemoveType) TypesToRemove.Add(FT);
								bRemoved = true;
							}
						}
						return true; // continue
					});
					if (TypesToRemove.Num() > 0)
					{
						IFA->RemoveFoliageType(TypesToRemove.GetData(), TypesToRemove.Num());
						RemovedTypeCount += TypesToRemove.Num();
					}
				}

				if (bRemoved)
					Session.Log(FString::Printf(TEXT("[OK] remove(\"foliage\") -> removed %d instance(s), %d type(s)"),
						RemovedCount, RemovedTypeCount));
				else
					Session.Log(TEXT("[FAIL] remove(\"foliage\") -> no matching foliage found"));
				return bRemoved ? sol::make_object(Lua, true) : sol::lua_nil;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type (actor|folder|foliage)"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// list(type?, filter?)
		// ================================================================
		LevelObj.set_function("list", [&Session](sol::table /*self*/,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> Filter, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] list -> no editor world")); return sol::lua_nil; }

			FString FType = TypeOpt.has_value() ? NeoLuaStr::ToFStringOpt(TypeOpt) : TEXT("actors");

			// ---- list("actors", {class?, folder?, name?, label?}) ----
			if (FType.Equals(TEXT("actors"), ESearchCase::IgnoreCase))
			{
				FString ClassFilter, FolderFilter, NameFilter;
				if (Filter.has_value())
				{
					sol::table F = Filter.value();
					if (auto V = F.get<sol::optional<std::string>>("class")) ClassFilter = NeoLuaStr::ToFStringOpt(V);
					if (auto V = F.get<sol::optional<std::string>>("folder")) FolderFilter = NeoLuaStr::ToFStringOpt(V);
					if (auto V = F.get<sol::optional<std::string>>("name")) NameFilter = NeoLuaStr::ToFStringOpt(V);
					if (NameFilter.IsEmpty())
					{
						if (auto V = F.get<sol::optional<std::string>>("label")) NameFilter = NeoLuaStr::ToFStringOpt(V);
					}
				}

				sol::table Results = Lua.create_table();
				int32 Idx = 1;

				for (TActorIterator<AActor> It(W); It; ++It)
				{
					AActor* A = *It;
					if (!A || A->IsA<AWorldSettings>()) continue;

					// Apply class filter
					if (!ClassFilter.IsEmpty() && !A->GetClass()->GetName().Contains(ClassFilter)) continue;

					// Apply folder filter
					if (!FolderFilter.IsEmpty())
					{
						FString AF = A->GetFolderPath().ToString();
						if (!AF.Contains(FolderFilter)) continue;
					}

					// Apply name filter
					if (!NameFilter.IsEmpty())
					{
						if (!A->GetActorLabel().Contains(NameFilter) && !A->GetName().Contains(NameFilter)) continue;
					}

					Results[Idx++] = ActorToTable(Lua, A);
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"actors\") -> %d"), Idx - 1));
				return Results;
			}

			// ---- list("folders") ----
			if (FType.Equals(TEXT("folders"), ESearchCase::IgnoreCase))
			{
				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				FActorFolders::Get().ForEachFolder(*W, [&](const FFolder& Folder) -> bool
				{
					Results[Idx++] = TCHAR_TO_UTF8(*Folder.GetPath().ToString());
					return true; // continue
				});
				Session.Log(FString::Printf(TEXT("[OK] list(\"folders\") -> %d"), Idx - 1));
				return Results;
			}

			// ---- list("landscapes") ----
			if (FType.Equals(TEXT("landscapes"), ESearchCase::IgnoreCase))
			{
				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
				{
					ALandscapeProxy* LP = *It;
					sol::table Entry = ActorToTable(Lua, LP);

					ULandscapeInfo* Info = LP->GetLandscapeInfo();
					if (Info)
					{
						int32 MinX, MinY, MaxX, MaxY;
						if (Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
						{
							Entry["extent_min"] = VectorToTable(Lua, FVector(MinX, MinY, 0));
							Entry["extent_max"] = VectorToTable(Lua, FVector(MaxX, MaxY, 0));
							Entry["resolution_x"] = MaxX - MinX + 1;
							Entry["resolution_y"] = MaxY - MinY + 1;
						}
					}
					Results[Idx++] = Entry;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"landscapes\") -> %d"), Idx - 1));
				return Results;
			}

			// ---- list("foliage") ----
			if (FType.Equals(TEXT("foliage"), ESearchCase::IgnoreCase))
			{
				UFoliageType_InstancedStaticMesh* RequestedType = nullptr;
				UStaticMesh* RequestedMesh = nullptr;
				bool bIncludeTransforms = false;
				int32 TransformLimit = 256;
				if (Filter.has_value())
				{
					sol::table F = Filter.value();
					std::string FoliageTypePath = F.get_or("foliage_type", std::string());
					std::string MeshPath = F.get_or("mesh", std::string());
					bIncludeTransforms = F.get_or("include_transforms", false);
					TransformLimit = FMath::Clamp(F.get_or("limit", 256), 1, 5000);
					if (!FoliageTypePath.empty())
					{
						RequestedType = NeoLuaAsset::Resolve<UFoliageType_InstancedStaticMesh>(
							NeoLuaStr::ToFString(FoliageTypePath));
						if (!RequestedType)
						{
							Session.Log(TEXT("[FAIL] list(\"foliage\") -> foliage_type not found"));
							return sol::lua_nil;
						}
					}
					if (!MeshPath.empty())
					{
						RequestedMesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFString(MeshPath));
						if (!RequestedMesh)
						{
							Session.Log(TEXT("[FAIL] list(\"foliage\") -> mesh not found"));
							return sol::lua_nil;
						}
					}
				}

				struct FFoliageListAggregate
				{
					UFoliageType* FoliageType = nullptr;
					UStaticMesh* Mesh = nullptr;
					int32 InstanceCount = 0;
					int32 FoliageActorCount = 0;
					FBox Bounds = FBox(EForceInit::ForceInit);
					TArray<FTransform> SampledTransforms;
				};
				TArray<FFoliageListAggregate> Aggregates;
				for (TActorIterator<AInstancedFoliageActor> It(W); It; ++It)
				{
					AInstancedFoliageActor* IFA = *It;
					IFA->ForEachFoliageInfo([&](UFoliageType* FoliageType, FFoliageInfo& Info)
					{
						if (RequestedType && FoliageType != RequestedType) return true;
						UFoliageType_InstancedStaticMesh* FISM =
							Cast<UFoliageType_InstancedStaticMesh>(FoliageType);
						if (RequestedMesh && (!FISM || FISM->Mesh != RequestedMesh)) return true;

						FFoliageListAggregate* Aggregate = Aggregates.FindByPredicate(
							[FoliageType](const FFoliageListAggregate& Candidate)
							{
								return Candidate.FoliageType == FoliageType;
							});
						if (!Aggregate)
						{
							FFoliageListAggregate& Added = Aggregates.AddDefaulted_GetRef();
							Added.FoliageType = FoliageType;
							Added.Mesh = FISM ? FISM->Mesh : nullptr;
							Aggregate = &Added;
						}
						Aggregate->FoliageActorCount++;
						Aggregate->InstanceCount += Info.Instances.Num();
						for (const FFoliageInstance& Instance : Info.Instances)
						{
							const FTransform WorldTransform = Instance.GetInstanceWorldTransform();
							Aggregate->Bounds += WorldTransform.GetLocation();
							if (bIncludeTransforms && Aggregate->SampledTransforms.Num() < TransformLimit)
								Aggregate->SampledTransforms.Add(WorldTransform);
						}
						return true; // continue
					});
				}

				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				for (const FFoliageListAggregate& Aggregate : Aggregates)
				{
					sol::table Entry = Lua.create_table();
					Entry["type"] = TCHAR_TO_UTF8(*Aggregate.FoliageType->GetName());
					Entry["type_path"] = TCHAR_TO_UTF8(*Aggregate.FoliageType->GetPathName());
					Entry["is_asset"] = Aggregate.FoliageType->IsAsset();
					if (Aggregate.Mesh) Entry["mesh"] = TCHAR_TO_UTF8(*Aggregate.Mesh->GetPathName());
					Entry["instance_count"] = Aggregate.InstanceCount;
					Entry["foliage_actor_count"] = Aggregate.FoliageActorCount;
					if (Aggregate.Bounds.IsValid) Entry["bounds"] = BoxToTable(Lua, Aggregate.Bounds);

					if (bIncludeTransforms)
					{
						sol::table TransformTable = Lua.create_table();
						for (int32 InstanceIndex = 0;
							InstanceIndex < Aggregate.SampledTransforms.Num(); ++InstanceIndex)
						{
							TransformTable[InstanceIndex + 1] =
								TransformToTable(Lua, Aggregate.SampledTransforms[InstanceIndex]);
						}
						Entry["transforms"] = TransformTable;
						Entry["sampled_transform_count"] = Aggregate.SampledTransforms.Num();
						Entry["transforms_truncated"] =
							Aggregate.SampledTransforms.Num() < Aggregate.InstanceCount;
					}
					Results[Idx++] = Entry;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"foliage\") -> %d types"), Aggregates.Num()));
				return Results;
			}

			// ---- list("splines", {actor?, component?, coordinate_space?, sample_count?, sample_distances?, include_meshes?}) ----
			if (FType.Equals(TEXT("splines"), ESearchCase::IgnoreCase))
			{
				FString ActorFilter;
				FString ComponentFilter;
				ESplineCoordinateSpace::Type CoordinateSpace = ESplineCoordinateSpace::World;
				int32 SampleCount = 0;
				TArray<float> RequestedDistances;
				bool bIncludeMeshes = true;
				if (Filter.has_value())
				{
					sol::table F = Filter.value();
					ActorFilter = NeoLuaStr::ToFString(
						F.get_or("actor", std::string()));
					ComponentFilter = NeoLuaStr::ToFString(
						F.get_or("component", std::string()));
					const FString CoordinateText = NeoLuaStr::ToFString(
						F.get_or("coordinate_space", std::string("world")));
					if (CoordinateText.Equals(TEXT("local"), ESearchCase::IgnoreCase))
						CoordinateSpace = ESplineCoordinateSpace::Local;
					else if (!CoordinateText.Equals(TEXT("world"), ESearchCase::IgnoreCase))
					{
						Session.Log(TEXT("[FAIL] list(\"splines\") -> coordinate_space must be world or local"));
						return sol::lua_nil;
					}
					SampleCount = FMath::Clamp(F.get_or("sample_count", 0), 0, 1000);
					bIncludeMeshes = F.get_or("include_meshes", true);
					if (auto Distances = F.get<sol::optional<sol::table>>("sample_distances"))
					{
						for (auto& Pair : Distances.value())
						{
							if (Pair.second.is<double>())
								RequestedDistances.Add(static_cast<float>(Pair.second.as<double>()));
							else if (Pair.second.is<int>())
								RequestedDistances.Add(static_cast<float>(Pair.second.as<int>()));
						}
					}
				}

				sol::table Results = Lua.create_table();
				int32 ResultIndex = 1;
				for (TActorIterator<AActor> It(W); It; ++It)
				{
					AActor* Actor = *It;
					if (!Actor || Actor->IsA<AWorldSettings>()) continue;
					if (!ActorFilter.IsEmpty()
						&& !Actor->GetActorLabel().Equals(ActorFilter, ESearchCase::IgnoreCase)
						&& !Actor->GetName().Equals(ActorFilter, ESearchCase::IgnoreCase))
						continue;

					TInlineComponentArray<USplineComponent*> Splines;
					Actor->GetComponents(Splines);
					for (USplineComponent* Spline : Splines)
					{
						if (!Spline) continue;
						if (!ComponentFilter.IsEmpty()
							&& !Spline->GetName().Equals(ComponentFilter, ESearchCase::IgnoreCase))
							continue;

						sol::table Entry = Lua.create_table();
						Entry["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
						Entry["component"] = TCHAR_TO_UTF8(*Spline->GetName());
						Entry["coordinate_space"] =
							CoordinateSpace == ESplineCoordinateSpace::World ? "world" : "local";
						Entry["point_count"] = Spline->GetNumberOfSplinePoints();
						Entry["segment_count"] = Spline->GetNumberOfSplineSegments();
						Entry["closed"] = Spline->IsClosedLoop();
						Entry["length"] = Spline->GetSplineLength();

						sol::table Points = Lua.create_table();
						for (int32 PointIndex = 0;
							PointIndex < Spline->GetNumberOfSplinePoints(); ++PointIndex)
						{
							const float InputKey =
								Spline->GetInputKeyValueAtSplinePoint(PointIndex);
							sol::table Point = Lua.create_table();
							Point["index"] = PointIndex;
							Point["number"] = PointIndex + 1;
							Point["input_key"] = InputKey;
							Point["distance"] =
								Spline->GetDistanceAlongSplineAtSplinePoint(PointIndex);
							Point["location"] = VectorToTable(
								Lua, Spline->GetLocationAtSplinePoint(
									PointIndex, CoordinateSpace));
							Point["arrive_tangent"] = VectorToTable(
								Lua, Spline->GetArriveTangentAtSplinePoint(
									PointIndex, CoordinateSpace));
							Point["leave_tangent"] = VectorToTable(
								Lua, Spline->GetLeaveTangentAtSplinePoint(
									PointIndex, CoordinateSpace));
							Point["rotation"] = RotatorToTable(
								Lua, Spline->GetRotationAtSplinePoint(
									PointIndex, CoordinateSpace));
							Point["roll"] = Spline->GetRollAtSplineInputKey(
								InputKey, CoordinateSpace);
							Point["scale"] = VectorToTable(
								Lua, Spline->GetScaleAtSplinePoint(PointIndex));
							Point["type"] = TCHAR_TO_UTF8(
								SplinePointTypeName(
									Spline->GetSplinePointType(PointIndex)));
							Points[PointIndex + 1] = Point;
						}
						Entry["points"] = Points;

						TArray<float> SampleDistances = RequestedDistances;
						const float SplineLength = Spline->GetSplineLength();
						if (SampleDistances.Num() == 0 && SampleCount > 0)
						{
							SampleDistances.Reserve(SampleCount);
							for (int32 SampleIndex = 0; SampleIndex < SampleCount; ++SampleIndex)
							{
								float Alpha = 0.0f;
								if (Spline->IsClosedLoop())
									Alpha = static_cast<float>(SampleIndex)
										/ static_cast<float>(SampleCount);
								else if (SampleCount > 1)
									Alpha = static_cast<float>(SampleIndex)
										/ static_cast<float>(SampleCount - 1);
								SampleDistances.Add(SplineLength * Alpha);
							}
						}

						sol::table Samples = Lua.create_table();
						for (int32 SampleIndex = 0;
							SampleIndex < SampleDistances.Num(); ++SampleIndex)
						{
							const float Distance =
								FMath::Clamp(SampleDistances[SampleIndex], 0.0f, SplineLength);
							sol::table Sample = Lua.create_table();
							Sample["index"] = SampleIndex;
							Sample["distance"] = Distance;
							Sample["input_key"] =
								Spline->GetInputKeyValueAtDistanceAlongSpline(Distance);
							Sample["location"] = VectorToTable(
								Lua, Spline->GetLocationAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["direction"] = VectorToTable(
								Lua, Spline->GetDirectionAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["up_vector"] = VectorToTable(
								Lua, Spline->GetUpVectorAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["right_vector"] = VectorToTable(
								Lua, Spline->GetRightVectorAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["tangent"] = VectorToTable(
								Lua, Spline->GetTangentAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["rotation"] = RotatorToTable(
								Lua, Spline->GetRotationAtDistanceAlongSpline(
									Distance, CoordinateSpace));
							Sample["roll"] = Spline->GetRollAtDistanceAlongSpline(
								Distance, CoordinateSpace);
							Sample["scale"] = VectorToTable(
								Lua, Spline->GetScaleAtDistanceAlongSpline(Distance));
							Sample["transform"] = TransformToTable(
								Lua, Spline->GetTransformAtDistanceAlongSpline(
									Distance, CoordinateSpace, true));
							Samples[SampleIndex + 1] = Sample;
						}
						Entry["samples"] = Samples;
						Entry["sample_count"] = SampleDistances.Num();

						if (bIncludeMeshes)
						{
							struct FSplineMeshReadback
							{
								USplineMeshComponent* Component = nullptr;
								int32 SegmentIndex = MAX_int32;
							};
							TArray<FSplineMeshReadback> MeshReadbacks;
							const FName OwnerTag(*FString::Printf(
								TEXT("NeoStackSplineMesh:%s"), *Spline->GetName()));
							const FString SegmentTagPrefix = TEXT("NeoStackSplineSegment:");
							TInlineComponentArray<USplineMeshComponent*> SplineMeshes;
							Actor->GetComponents(SplineMeshes);
							for (USplineMeshComponent* SplineMesh : SplineMeshes)
							{
								if (!SplineMesh || !SplineMesh->ComponentHasTag(OwnerTag))
									continue;
								FSplineMeshReadback& Readback =
									MeshReadbacks.AddDefaulted_GetRef();
								Readback.Component = SplineMesh;
								for (const FName& Tag : SplineMesh->ComponentTags)
								{
									const FString TagText = Tag.ToString();
									if (TagText.StartsWith(SegmentTagPrefix))
									{
										Readback.SegmentIndex =
											FCString::Atoi(*TagText.Mid(SegmentTagPrefix.Len()));
										break;
									}
								}
							}
							MeshReadbacks.Sort(
								[](const FSplineMeshReadback& A, const FSplineMeshReadback& B)
								{
									if (A.SegmentIndex != B.SegmentIndex)
										return A.SegmentIndex < B.SegmentIndex;
									return A.Component->GetName() < B.Component->GetName();
								});

							sol::table MeshSegments = Lua.create_table();
							for (int32 MeshIndex = 0;
								MeshIndex < MeshReadbacks.Num(); ++MeshIndex)
							{
								USplineMeshComponent* SplineMesh =
									MeshReadbacks[MeshIndex].Component;
								sol::table MeshEntry = Lua.create_table();
								MeshEntry["segment_index"] =
									MeshReadbacks[MeshIndex].SegmentIndex;
								MeshEntry["component"] =
									TCHAR_TO_UTF8(*SplineMesh->GetName());
								MeshEntry["source_spline"] =
									TCHAR_TO_UTF8(*Spline->GetName());
								MeshEntry["attached_to"] =
									SplineMesh->GetAttachParent()
										? TCHAR_TO_UTF8(*SplineMesh->GetAttachParent()->GetName())
										: "";
								MeshEntry["mesh"] =
									SplineMesh->GetStaticMesh()
										? TCHAR_TO_UTF8(*SplineMesh->GetStaticMesh()->GetPathName())
										: "";
								MeshEntry["forward_axis"] =
									TCHAR_TO_UTF8(SplineMeshAxisName(
										SplineMesh->GetForwardAxis()));
								MeshEntry["start_position"] =
									VectorToTable(Lua, SplineMesh->GetStartPosition());
								MeshEntry["start_tangent"] =
									VectorToTable(Lua, SplineMesh->GetStartTangent());
								MeshEntry["end_position"] =
									VectorToTable(Lua, SplineMesh->GetEndPosition());
								MeshEntry["end_tangent"] =
									VectorToTable(Lua, SplineMesh->GetEndTangent());
								MeshEntry["start_roll"] =
									FMath::RadiansToDegrees(SplineMesh->GetStartRoll());
								MeshEntry["end_roll"] =
									FMath::RadiansToDegrees(SplineMesh->GetEndRoll());
								MeshEntry["start_scale"] =
									Vector2DToTable(Lua, SplineMesh->GetStartScale());
								MeshEntry["end_scale"] =
									Vector2DToTable(Lua, SplineMesh->GetEndScale());
								MeshEntry["collision"] =
									SplineMesh->GetCollisionEnabled()
										!= ECollisionEnabled::NoCollision;
								MeshEntry["registered"] = SplineMesh->IsRegistered();
								MeshSegments[MeshIndex + 1] = MeshEntry;
							}
							Entry["mesh_segments"] = MeshSegments;
							Entry["mesh_segment_count"] = MeshReadbacks.Num();
						}

						Results[ResultIndex++] = Entry;
					}
				}
				Session.Log(FString::Printf(
					TEXT("[OK] list(\"splines\") -> %d spline(s)"),
					ResultIndex - 1));
				return Results;
			}

			// ---- list("landscape_splines") ----
			if (FType.Equals(TEXT("landscape_splines"), ESearchCase::IgnoreCase))
			{
				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
				{
					ULandscapeSplinesComponent* Splines = (*It)->GetSplinesComponent();
					if (!Splines) continue;
					const auto& CPs = Splines->GetControlPoints();
					const auto& Segs = Splines->GetSegments();
					for (int32 SegIdx = 0; SegIdx < Segs.Num(); ++SegIdx)
					{
						sol::table Entry = Lua.create_table();
						ULandscapeSplineSegment* Seg = Segs[SegIdx];
						if (Seg && Seg->Connections[0].ControlPoint && Seg->Connections[1].ControlPoint)
						{
							FTransform LtoW = (*It)->LandscapeActorToWorld();
							Entry["start"] = VectorToTable(Lua, LtoW.TransformPosition(Seg->Connections[0].ControlPoint->Location));
							Entry["end"] = VectorToTable(Lua, LtoW.TransformPosition(Seg->Connections[1].ControlPoint->Location));
							Entry["width"] = Seg->Connections[0].ControlPoint->Width;
							Entry["landscape"] = TCHAR_TO_UTF8(*(*It)->GetActorLabel());
						}
						Results[Idx++] = Entry;
					}
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"landscape_splines\") -> %d segments"), Idx - 1));
				return Results;
			}

			// ---- list("landscape_layers", {landscape?=0}) ----
			if (FType.Equals(TEXT("landscape_layers"), ESearchCase::IgnoreCase))
			{
				int32 LandscapeIdx = 0;
				if (Filter.has_value()) LandscapeIdx = Filter.value().get_or("landscape", 0);

				ALandscapeProxy* LP = FindLandscapeByIndex(W, LandscapeIdx);
				if (!LP) { Session.Log(TEXT("[FAIL] list(\"landscape_layers\") -> no landscape found")); return sol::lua_nil; }

				ULandscapeInfo* Info = LP->GetLandscapeInfo();
				if (!Info) { Session.Log(TEXT("[FAIL] list(\"landscape_layers\") -> no landscape info")); return sol::lua_nil; }

				sol::table Results = Lua.create_table();
				int32 Idx = 1;
				for (const FLandscapeInfoLayerSettings& Layer : Info->Layers)
				{
					if (!Layer.LayerInfoObj) continue;
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*Layer.LayerName.ToString());
					Entry["layer_info"] = TCHAR_TO_UTF8(*Layer.LayerInfoObj->GetPathName());
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
					if (Layer.LayerInfoObj->GetPhysicalMaterial())
						Entry["physical_material"] = TCHAR_TO_UTF8(*Layer.LayerInfoObj->GetPhysicalMaterial()->GetPathName());
#else
					if (Layer.LayerInfoObj->PhysMaterial)
						Entry["physical_material"] = TCHAR_TO_UTF8(*Layer.LayerInfoObj->PhysMaterial->GetPathName());
#endif
					Results[Idx++] = Entry;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"landscape_layers\") -> %d layers"), Idx - 1));
				return Results;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type (actors|folders|landscapes|foliage|splines|landscape_splines|landscape_layers)"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// get_heightmap({landscape?=0, region?={x1,y1,x2,y2}, sample_step?=1}) -> table of heights
		// Reads landscape height data. Returns array of {x, y, height} in world units.
		// sample_step controls sampling resolution (1=every vertex, 4=every 4th vertex)
		// ================================================================
		LevelObj.set_function("get_heightmap", [&Session](sol::table /*self*/,
			sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] get_heightmap -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIdx = 0;
			int32 SampleStep = 1;
			bool bHasRegion = false;
			int32 RX1 = 0, RY1 = 0, RX2 = 0, RY2 = 0;

			if (Params.has_value())
			{
				sol::table P = Params.value();
				LandscapeIdx = P.get_or("landscape", 0);
				SampleStep = FMath::Max(1, P.get_or("sample_step", 1));
				if (auto R = P.get<sol::optional<sol::table>>("region"))
				{
					bHasRegion = true;
					RX1 = static_cast<int32>(R.value().get_or("x1", 0.0));
					RY1 = static_cast<int32>(R.value().get_or("y1", 0.0));
					RX2 = static_cast<int32>(R.value().get_or("x2", 0.0));
					RY2 = static_cast<int32>(R.value().get_or("y2", 0.0));
				}
			}

			ALandscapeProxy* LP = FindLandscapeByIndex(W, LandscapeIdx);
			if (!LP) { Session.Log(TEXT("[FAIL] get_heightmap -> no landscape found")); return sol::lua_nil; }

			ULandscapeInfo* Info = LP->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] get_heightmap -> no landscape info")); return sol::lua_nil; }

			// Get landscape extent if no region specified
			int32 MinX, MinY, MaxX, MaxY;
			if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
			{
				Session.Log(TEXT("[FAIL] get_heightmap -> could not get landscape extent"));
				return sol::lua_nil;
			}

			if (bHasRegion)
			{
				MinX = FMath::Max(MinX, RX1);
				MinY = FMath::Max(MinY, RY1);
				MaxX = FMath::Min(MaxX, RX2);
				MaxY = FMath::Min(MaxY, RY2);
			}

			int32 Width = MaxX - MinX + 1;
			int32 Height = MaxY - MinY + 1;

			// Safety cap: max 2048x2048 at step=1
			if ((Width / SampleStep) * (Height / SampleStep) > 2048 * 2048)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] get_heightmap -> region too large (%dx%d at step=%d). Use a smaller region or larger sample_step"),
					Width, Height, SampleStep));
				return sol::lua_nil;
			}

			// Read height data
			TArray<uint16> HeightData;
			HeightData.SetNum(Width * Height);
			{
				// Read the final merged runtime heightmap, independent of editor-mode
				// selection or a stale shared EditingLayer value.
				FLandscapeEditDataInterface ReadInterface(Info, FGuid());
				ReadInterface.GetHeightDataFast(MinX, MinY, MaxX, MaxY, HeightData.GetData(), 0);
			}

			// Convert to world heights and return as table
			FTransform LtoW = LP->LandscapeActorToWorld();
			FVector Scale = LtoW.GetScale3D();

			sol::table Result = Lua.create_table();
			Result["min_x"] = MinX;
			Result["min_y"] = MinY;
			Result["max_x"] = MaxX;
			Result["max_y"] = MaxY;
			Result["sample_step"] = SampleStep;

			sol::table Heights = Lua.create_table();
			int32 Idx = 1;
			for (int32 Y = 0; Y < Height; Y += SampleStep)
			{
				for (int32 X = 0; X < Width; X += SampleStep)
				{
					uint16 RawHeight = HeightData[Y * Width + X];
					// Convert uint16 to world height: center at 32768, scale by Z
					double WorldHeight = (static_cast<double>(RawHeight) - 32768.0) * Scale.Z / 128.0;
					Heights[Idx++] = WorldHeight;
				}
			}
			Result["heights"] = Heights;
			Result["width"] = (Width + SampleStep - 1) / SampleStep;
			Result["height"] = (Height + SampleStep - 1) / SampleStep;

			Session.Log(FString::Printf(TEXT("[OK] get_heightmap -> %dx%d samples (%d total, step=%d)"),
				(Width + SampleStep - 1) / SampleStep, (Height + SampleStep - 1) / SampleStep, Idx - 1, SampleStep));
			return Result;
		});

		// ================================================================
		// get_weightmap({landscape?=0, layer="LayerName", region?={x1,y1,x2,y2}, sample_step?=1}) -> table of weights
		// Reads landscape paint layer weights (0-255) for a specific layer.
		// ================================================================
		LevelObj.set_function("get_weightmap", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] get_weightmap -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIdx = Params.get_or("landscape", 0);
			std::string LayerStr = Params.get_or("layer", std::string());
			int32 SampleStep = FMath::Max(1, Params.get_or("sample_step", 1));

			if (LayerStr.empty())
			{
				Session.Log(TEXT("[FAIL] get_weightmap -> 'layer' name required"));
				return sol::lua_nil;
			}

			ALandscapeProxy* LP = FindLandscapeByIndex(W, LandscapeIdx);
			if (!LP) { Session.Log(TEXT("[FAIL] get_weightmap -> no landscape found")); return sol::lua_nil; }

			ULandscapeInfo* Info = LP->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] get_weightmap -> no landscape info")); return sol::lua_nil; }

			// Find the layer info object
			FName LayerName = FName(NeoLuaStr::ToFString(LayerStr));
			ULandscapeLayerInfoObject* LayerInfo = nullptr;
			for (const FLandscapeInfoLayerSettings& Layer : Info->Layers)
			{
				if (Layer.LayerName == LayerName && Layer.LayerInfoObj)
				{
					LayerInfo = Layer.LayerInfoObj;
					break;
				}
			}
			if (!LayerInfo)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] get_weightmap -> layer '%s' not found"), *LayerName.ToString()));
				return sol::lua_nil;
			}

			// Get extent
			int32 MinX, MinY, MaxX, MaxY;
			if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
			{
				Session.Log(TEXT("[FAIL] get_weightmap -> could not get landscape extent"));
				return sol::lua_nil;
			}

			if (auto R = Params.get<sol::optional<sol::table>>("region"))
			{
				MinX = FMath::Max(MinX, static_cast<int32>(R.value().get_or("x1", 0.0)));
				MinY = FMath::Max(MinY, static_cast<int32>(R.value().get_or("y1", 0.0)));
				MaxX = FMath::Min(MaxX, static_cast<int32>(R.value().get_or("x2", 0.0)));
				MaxY = FMath::Min(MaxY, static_cast<int32>(R.value().get_or("y2", 0.0)));
			}

			int32 Width = MaxX - MinX + 1;
			int32 Height = MaxY - MinY + 1;

			if ((Width / SampleStep) * (Height / SampleStep) > 2048 * 2048)
			{
				Session.Log(TEXT("[FAIL] get_weightmap -> region too large. Use smaller region or larger sample_step"));
				return sol::lua_nil;
			}

			// Read alpha/weight data
			TArray<uint8> AlphaData;
			AlphaData.SetNum(Width * Height);
			{
				// Public readback is the final merged weightmap, not whichever edit
				// layer happens to be selected in the Landscape editor UI.
				FLandscapeEditDataInterface ReadInterface(Info, FGuid());
				ReadInterface.GetWeightDataFast(LayerInfo, MinX, MinY, MaxX, MaxY, AlphaData.GetData(), 0);
			}

			sol::table Result = Lua.create_table();
			Result["layer"] = TCHAR_TO_UTF8(*LayerName.ToString());
			Result["min_x"] = MinX;
			Result["min_y"] = MinY;
			Result["max_x"] = MaxX;
			Result["max_y"] = MaxY;
			Result["sample_step"] = SampleStep;

			sol::table Weights = Lua.create_table();
			int32 Idx = 1;
			for (int32 Y = 0; Y < Height; Y += SampleStep)
			{
				for (int32 X = 0; X < Width; X += SampleStep)
				{
					Weights[Idx++] = static_cast<int>(AlphaData[Y * Width + X]);
				}
			}
			Result["weights"] = Weights;
			Result["width"] = (Width + SampleStep - 1) / SampleStep;
			Result["height"] = (Height + SampleStep - 1) / SampleStep;

			Session.Log(FString::Printf(TEXT("[OK] get_weightmap(\"%s\") -> %dx%d samples"),
				*LayerName.ToString(), (Width + SampleStep - 1) / SampleStep, (Height + SampleStep - 1) / SampleStep));
			return Result;
		});

		// ================================================================
		// configure(type, id, params)
		// ================================================================
		LevelObj.set_function("configure", [&Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] configure -> no editor world")); return sol::lua_nil; }

			// ---- configure("actor", "Name", {location?, rotation?, scale?, label?, folder?, mesh?, material?, property?}) ----
			if (FType.Equals(TEXT("actor"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>()) { Session.Log(TEXT("[FAIL] configure(\"actor\") -> name/label required")); return sol::lua_nil; }
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] configure(\"actor\") -> params required")); return sol::lua_nil; }

				FString ActorId = NeoLuaStr::ToFString(Id.as<std::string>());
				AActor* Actor = FindActorByNameOrLabel(W, ActorId);
				if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] configure(\"actor\", \"%s\") -> not found"), *ActorId)); return sol::lua_nil; }

				sol::table P = Params.value();
				TOptional<EComponentMobility::Type> RequestedMobility;
				if (auto MobilityValue = P.get<sol::optional<std::string>>("mobility"))
				{
					EComponentMobility::Type ParsedMobility = EComponentMobility::Static;
					const FString MobilityText = NeoLuaStr::ToFStringOpt(MobilityValue);
					if (!TryParseActorMobility(MobilityText, ParsedMobility))
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] configure(\"actor\", \"%s\") -> invalid mobility '%s' (expected static, stationary, or movable)"),
							*ActorId, *MobilityText));
						return sol::lua_nil;
					}
					if (!Actor->GetRootComponent())
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] configure(\"actor\", \"%s\") -> actor has no root scene component for mobility"),
							*ActorId));
						return sol::lua_nil;
					}
					RequestedMobility = ParsedMobility;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDConfigure", "Level Design: Configure Actor"));
				Actor->Modify();

				TArray<FString> Changes;

				if (auto LT = P.get<sol::optional<sol::table>>("location"))
				{
					Actor->SetActorLocation(TableToVector(LT.value()));
					Changes.Add(TEXT("location"));
				}
				if (auto RT = P.get<sol::optional<sol::table>>("rotation"))
				{
					Actor->SetActorRotation(TableToRotator(RT.value()));
					Changes.Add(TEXT("rotation"));
				}
				if (auto ST = P.get<sol::optional<sol::table>>("scale"))
				{
					Actor->SetActorScale3D(TableToVector(ST.value()));
					Changes.Add(TEXT("scale"));
				}
				if (auto V = P.get<sol::optional<std::string>>("label"))
				{
					Actor->SetActorLabel(NeoLuaStr::ToFStringOpt(V));
					Changes.Add(TEXT("label"));
				}
				if (auto V = P.get<sol::optional<std::string>>("folder"))
				{
					Actor->SetFolderPath(::FName(NeoLuaStr::ToFStringOpt(V)));
					Changes.Add(TEXT("folder"));
				}
				if (auto V = P.get<sol::optional<std::string>>("mesh"))
				{
					UStaticMesh* NewMesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFStringOpt(V));
					if (NewMesh)
					{
						if (UStaticMeshComponent* SMC = Actor->FindComponentByClass<UStaticMeshComponent>())
						{
							SMC->SetStaticMesh(NewMesh);
							Changes.Add(TEXT("mesh"));
						}
					}
				}
				if (auto V = P.get<sol::optional<std::string>>("material"))
				{
					UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
					if (Mat)
					{
						if (UStaticMeshComponent* SMC = Actor->FindComponentByClass<UStaticMeshComponent>())
						{
							SMC->SetMaterial(0, Mat);
							Changes.Add(TEXT("material"));
						}
					}
				}
				// Property bag — set arbitrary UPROPERTYs
				if (auto PropT = P.get<sol::optional<sol::table>>("property"))
				{
					// Resolve target object: actor, specific component, or root component fallback
					UObject* ComponentTarget = nullptr;
					if (auto CompOpt = P.get<sol::optional<std::string>>("component"))
					{
						FString CompKey = NeoLuaStr::ToFStringOpt(CompOpt);
						// Try matching by component name or class name
						TArray<UActorComponent*> AllComps;
						Actor->GetComponents(AllComps);
						for (UActorComponent* Comp : AllComps)
						{
							if (Comp->GetName() == CompKey || Comp->GetReadableName() == CompKey
								|| Comp->GetClass()->GetName() == CompKey)
							{
								ComponentTarget = Comp;
								break;
							}
						}
						if (!ComponentTarget)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] configure -> component '%s' not found on actor"), *CompKey));
						}
					}

					for (auto& KV : PropT.value())
					{
						if (!KV.first.is<std::string>() || !KV.second.is<std::string>()) continue;
						FString PropName = NeoLuaStr::ToFString(KV.first.as<std::string>());
						FString PropValue = NeoLuaStr::ToFString(KV.second.as<std::string>());

						// Check for dot-notation (nested struct property)
						if (PropName.Contains(TEXT(".")))
						{
							TArray<FString> Segments;
							PropName.ParseIntoArray(Segments, TEXT("."), true);
							if (Segments.Num() < 2) continue;

							// Determine base target object
							UObject* BaseTarget = ComponentTarget ? ComponentTarget : static_cast<UObject*>(Actor);
							FProperty* TopProp = NeoLuaProperty::FindPropertyByName(BaseTarget->GetClass(), Segments[0]);
							if (!TopProp && !ComponentTarget)
							{
								if (USceneComponent* Root = Actor->GetRootComponent())
								{
									FProperty* RootProp = NeoLuaProperty::FindPropertyByName(Root->GetClass(), Segments[0]);
									if (RootProp) { BaseTarget = Root; TopProp = RootProp; }
								}
							}
							if (!TopProp)
							{
								Session.Log(FString::Printf(TEXT("[FAIL] configure -> property '%s' not found (failed at '%s')"), *PropName, *Segments[0]));
								continue;
							}

							// Walk the chain
							FProperty* CurrentProp = TopProp;
							void* ContainerPtr = BaseTarget;
							bool bFailed = false;
							for (int32 i = 1; i < Segments.Num(); ++i)
							{
								FStructProperty* StructProp = CastField<FStructProperty>(CurrentProp);
								if (!StructProp || !StructProp->Struct)
								{
									Session.Log(FString::Printf(TEXT("[FAIL] configure -> property '%s' not found ('%s' is not a struct)"), *PropName, *Segments[i-1]));
									bFailed = true;
									break;
								}
								void* StructDataPtr = StructProp->ContainerPtrToValuePtr<void>(ContainerPtr);
								FProperty* NextProp = NeoLuaProperty::FindPropertyByName(StructProp->Struct, Segments[i]);
								if (!NextProp)
								{
									Session.Log(FString::Printf(TEXT("[FAIL] configure -> property '%s' not found (failed at '%s')"), *PropName, *Segments[i]));
									bFailed = true;
									break;
								}
								ContainerPtr = StructDataPtr;
								CurrentProp = NextProp;
							}
							if (bFailed) continue;

							// Set value: CurrentProp is the leaf, ContainerPtr is its container
							BaseTarget->Modify();
							BaseTarget->PreEditChange(TopProp);
							FString Error;
							void* ValuePtr = CurrentProp->ContainerPtrToValuePtr<void>(ContainerPtr);
							if (!ValuePtr || !NeoLuaProperty::SetPropertyValueFromStringSafe(CurrentProp, ValuePtr, BaseTarget, PropValue, Error))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] configure -> property '%s' failed to import value '%s' (%s)"), *PropName, *PropValue, *Error));
								continue;
							}
							FPropertyChangedEvent PropEvent(TopProp, EPropertyChangeType::ValueSet);
							BaseTarget->PostEditChangeProperty(PropEvent);
							Changes.Add(PropName);
							continue;
						}

						// Flat property (no dot), with component target support
						UObject* Target = ComponentTarget ? ComponentTarget : static_cast<UObject*>(Actor);
						FProperty* Prop = NeoLuaProperty::FindPropertyByName(Target->GetClass(), PropName);
						if (!Prop && !ComponentTarget)
						{
							// Try root component fallback
							if (USceneComponent* Root = Actor->GetRootComponent())
							{
								FProperty* RootProp = NeoLuaProperty::FindPropertyByName(Root->GetClass(), PropName);
								if (RootProp) { Target = Root; Prop = RootProp; }
							}
						}
						if (Prop)
						{
							Target->Modify();
							Target->PreEditChange(Prop);
							FString Error;
							if (NeoLuaProperty::SetPropertyValueFromStringSafe(
								Prop,
								Prop->ContainerPtrToValuePtr<void>(Target),
								Target,
								PropValue,
								Error))
							{
								FPropertyChangedEvent PropEvent(Prop, EPropertyChangeType::ValueSet);
								Target->PostEditChangeProperty(PropEvent);
								Changes.Add(PropName);
							}
							else
							{
								FPropertyChangedEvent FailEvent(Prop, EPropertyChangeType::Unspecified);
								Target->PostEditChangeProperty(FailEvent);
								Session.Log(FString::Printf(TEXT("[FAIL] configure -> property '%s' failed to import value '%s' (%s)"), *PropName, *PropValue, *Error));
							}
						}
					}
				}

				// Attach support
				if (auto V = P.get<sol::optional<std::string>>("attach_to"))
				{
					AActor* Parent = FindActorByNameOrLabel(W, NeoLuaStr::ToFStringOpt(V));
					if (Parent)
					{
						Actor->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
						Changes.Add(TEXT("attach"));
					}
				}

				// Tags (add/remove/set)
				if (auto TagsTable = P.get<sol::optional<sol::table>>("tags"))
				{
					Actor->Tags.Empty();
					for (auto& Pair : TagsTable.value())
					{
						if (Pair.second.is<std::string>())
							Actor->Tags.AddUnique(FName(NeoLuaStr::ToFString(Pair.second.as<std::string>())));
					}
					Changes.Add(TEXT("tags"));
				}
				if (auto V = P.get<sol::optional<std::string>>("add_tag"))
				{
					Actor->Tags.AddUnique(FName(NeoLuaStr::ToFStringOpt(V)));
					Changes.Add(TEXT("add_tag"));
				}
				if (auto V = P.get<sol::optional<std::string>>("remove_tag"))
				{
					Actor->Tags.Remove(FName(NeoLuaStr::ToFStringOpt(V)));
					Changes.Add(TEXT("remove_tag"));
				}

				// Visibility
				if (auto V = P.get<sol::optional<bool>>("hidden"))
				{
					Actor->SetIsTemporarilyHiddenInEditor(V.value());
					Changes.Add(TEXT("hidden"));
				}

				// Mobility
				if (RequestedMobility.IsSet())
				{
					USceneComponent* Root = Actor->GetRootComponent();
					Root->SetMobility(RequestedMobility.GetValue());
					if (Root->Mobility != RequestedMobility.GetValue())
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] configure(\"actor\", \"%s\") -> mobility write did not persist"),
							*ActorId));
						return sol::lua_nil;
					}
					Changes.Add(TEXT("mobility"));
				}

				// Layer management
				if (auto V = P.get<sol::optional<std::string>>("add_layer"))
				{
					ULayersSubsystem* LayersSub = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
					if (LayersSub)
					{
						LayersSub->AddActorToLayer(Actor, FName(NeoLuaStr::ToFStringOpt(V)));
						Changes.Add(TEXT("add_layer"));
					}
				}
				if (auto V = P.get<sol::optional<std::string>>("remove_layer"))
				{
					ULayersSubsystem* LayersSub = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
					if (LayersSub)
					{
						LayersSub->RemoveActorFromLayer(Actor, FName(NeoLuaStr::ToFStringOpt(V)));
						Changes.Add(TEXT("remove_layer"));
					}
				}

				Actor->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"actor\", \"%s\") -> %s"),
					*ActorId, *FString::Join(Changes, TEXT(", "))));
				return ActorToTable(Lua, Actor);
			}

			// ---- configure("landscape", index, {material?}) ----
			if (FType.Equals(TEXT("landscape"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] configure(\"landscape\") -> params required")); return sol::lua_nil; }
				int32 Index = Id.is<int>() ? Id.as<int>() : 0;

				int32 Current = 0;
				ALandscapeProxy* Target = nullptr;
				for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
				{
					if (Current == Index) { Target = *It; break; }
					Current++;
				}
				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] configure(\"landscape\", %d) -> not found"), Index)); return sol::lua_nil; }

				sol::table P = Params.value();
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDConfigLandscape", "Level Design: Configure Landscape"));
				Target->Modify();

				if (auto V = P.get<sol::optional<std::string>>("material"))
				{
					UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
					if (Mat) SetLandscapeMaterialChecked(Target, Mat);
				}

				Target->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"landscape\", %d)"), Index));
				return ActorToTable(Lua, Target);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> unknown type (actor|landscape)"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// sculpt(params)
		// ================================================================
		LevelObj.set_function("sculpt", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] sculpt -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = nullptr;
			{
				int32 Idx = 0;
				for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
				{
					if (Idx == LandscapeIndex) { Target = *It; break; }
					Idx++;
				}
			}
			if (!Target) { Session.Log(TEXT("[FAIL] sculpt -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) Info = Target->CreateLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] sculpt -> no landscape info")); return sol::lua_nil; }

			// Region
			sol::optional<sol::table> RegionOpt = Params.get<sol::optional<sol::table>>("region");
			int32 MinX, MinY, MaxX, MaxY;
			if (RegionOpt.has_value())
			{
				sol::table R = RegionOpt.value();
				MinX = R.get_or("x1", 0);
				MinY = R.get_or("y1", 0);
				MaxX = R.get_or("x2", 0);
				MaxY = R.get_or("y2", 0);
			}
			else
			{
				if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
				{
					Session.Log(TEXT("[FAIL] sculpt -> cannot get landscape extent"));
					return sol::lua_nil;
				}
			}

			int32 Width = MaxX - MinX + 1;
			int32 Height = MaxY - MinY + 1;
			if (Width <= 0 || Height <= 0) { Session.Log(TEXT("[FAIL] sculpt -> invalid region")); return sol::lua_nil; }

			// Safety: cap sculpt region to prevent OOM (2048x2048 = 4M vertices is safe)
			constexpr int32 MaxSculptDim = 2048;
			if (Width > MaxSculptDim || Height > MaxSculptDim)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] sculpt -> region %dx%d too large (max %dx%d per call). Use region={x1,y1,x2,y2} to sculpt in smaller chunks."), Width, Height, MaxSculptDim, MaxSculptDim));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDSculpt", "Level Design: Sculpt"));

			std::string ModeStr = Params.get_or("mode", std::string("set"));
			FString FMode = NeoLuaStr::ToFString(ModeStr);

			// Get default edit layer GUID for correct texture targeting in 5.6+ edit layer system
			const FGuid EditLayerGuid = GetDefaultLandscapeEditLayerGuid(Info);

			// Read existing height data (use explicit edit layer GUID)
			TArray<uint16> ExistingData;
			ExistingData.SetNum(Width * Height);
			{
				FLandscapeEditDataInterface ReadInterface(Info, EditLayerGuid);
				ReadInterface.GetHeightDataFast(MinX, MinY, MaxX, MaxY, ExistingData.GetData(), 0);
			}

			TArray<uint16> NewData;
			NewData.SetNum(Width * Height);

			// Convert user height values from world units to local height units
			double ZScale = FMath::Max(1.0, static_cast<double>(Target->GetActorScale3D().Z));

			if (FMode.Equals(TEXT("set"), ESearchCase::IgnoreCase))
			{
				float SetHeight = static_cast<float>(Params.get_or("height", 0.0) / ZScale);
				uint16 TexH = LandscapeDataAccess::GetTexHeight(SetHeight);
				for (int32 I = 0; I < NewData.Num(); ++I) NewData[I] = TexH;
			}
			else if (FMode.Equals(TEXT("add"), ESearchCase::IgnoreCase))
			{
				float AddHeight = static_cast<float>(Params.get_or("height", 1000.0) / ZScale);
				float Strength = static_cast<float>(Params.get_or("strength", 1.0));
				for (int32 I = 0; I < NewData.Num(); ++I)
				{
					float Existing = LandscapeDataAccess::GetLocalHeight(ExistingData[I]);
					NewData[I] = LandscapeDataAccess::GetTexHeight(Existing + AddHeight * Strength);
				}
			}
			else if (FMode.Equals(TEXT("noise"), ESearchCase::IgnoreCase))
			{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				double Amplitude = Params.get_or("amplitude", 3000.0);
				double Frequency = Params.get_or("frequency", 0.005);
				int32 Octaves = Params.get_or("octaves", 4);
				double Seed = Params.get_or("seed", 0.0);
				double Strength = Params.get_or("strength", 1.0);
				bool bAdditive = Params.get_or("additive", true);
				double Lacunarity = Params.get_or("lacunarity", 2.0);
				double Gain = Params.get_or("gain", 0.5);
				std::string NoiseMode = Params.get_or("noise_mode", std::string("standard"));

				// Convert amplitude from world units to local height units (ZScale already at outer scope)
				double LocalAmplitude = Amplitude / ZScale;

				UE::Geometry::EFBMMode FBMMode = UE::Geometry::EFBMMode::Standard;
				if (NoiseMode == "turbulent") FBMMode = UE::Geometry::EFBMMode::Turbulent;
				else if (NoiseMode == "ridge") FBMMode = UE::Geometry::EFBMMode::Ridge;

				for (int32 Y = 0; Y < Height; ++Y)
				{
					for (int32 X = 0; X < Width; ++X)
					{
						double NoiseVal = UE::Geometry::FractalBrownianMotionNoise<double>(
							FBMMode,
							static_cast<uint32>(Octaves),
							FVector2d((X + MinX + Seed) * Frequency, (Y + MinY + Seed) * Frequency),
							Lacunarity,
							Gain,
							0.0, // Smoothness
							1.0  // Gamma
						);
						double Total = NoiseVal * LocalAmplitude * Strength;

						float Existing = LandscapeDataAccess::GetLocalHeight(ExistingData[Y * Width + X]);
						float Final = bAdditive ? (Existing + static_cast<float>(Total)) : static_cast<float>(Total);
						NewData[Y * Width + X] = LandscapeDataAccess::GetTexHeight(Final);
					}
				}
#else
				Session.Log(TEXT("[FAIL] modify_landscape noise mode requires UE 5.6+"));
				NewData = ExistingData;
#endif
			}
			else if (FMode.Equals(TEXT("smooth"), ESearchCase::IgnoreCase))
			{
				int32 Iterations = Params.get_or("iterations", 3);
				float Strength = static_cast<float>(Params.get_or("strength", 0.5));

				// Copy existing
				NewData = ExistingData;

				for (int32 Iter = 0; Iter < Iterations; ++Iter)
				{
					TArray<uint16> Temp = NewData;
					for (int32 Y = 1; Y < Height - 1; ++Y)
					{
						for (int32 X = 1; X < Width - 1; ++X)
						{
							float Center = LandscapeDataAccess::GetLocalHeight(NewData[Y * Width + X]);
							float Avg = (
								LandscapeDataAccess::GetLocalHeight(NewData[(Y-1) * Width + X]) +
								LandscapeDataAccess::GetLocalHeight(NewData[(Y+1) * Width + X]) +
								LandscapeDataAccess::GetLocalHeight(NewData[Y * Width + (X-1)]) +
								LandscapeDataAccess::GetLocalHeight(NewData[Y * Width + (X+1)])
							) * 0.25f;
							float Blended = FMath::Lerp(Center, Avg, Strength);
							Temp[Y * Width + X] = LandscapeDataAccess::GetTexHeight(Blended);
						}
					}
					NewData = MoveTemp(Temp);
				}
			}
			else if (FMode.Equals(TEXT("flatten"), ESearchCase::IgnoreCase))
			{
				// Flatten to average or specified height
				float FlatHeight;
				if (auto V = Params.get<sol::optional<double>>("height"))
				{
					FlatHeight = static_cast<float>(V.value());
				}
				else
				{
					// Calculate average
					double Sum = 0.0;
					for (int32 I = 0; I < ExistingData.Num(); ++I)
						Sum += LandscapeDataAccess::GetLocalHeight(ExistingData[I]);
					FlatHeight = static_cast<float>(Sum / ExistingData.Num());
				}
				uint16 TexH = LandscapeDataAccess::GetTexHeight(FlatHeight);
				for (int32 I = 0; I < NewData.Num(); ++I) NewData[I] = TexH;
			}
			else if (FMode.Equals(TEXT("hole"), ESearchCase::IgnoreCase))
			{
				// Landscape visibility — 0 = hole, 255 = visible
				bool bFill = Params.get_or("fill", false); // fill=true restores visibility
				uint8 VisValue = bFill ? 255 : 0;

				TArray<uint8> VisData;
				VisData.SetNum(Width * Height);
				for (int32 I = 0; I < VisData.Num(); ++I) VisData[I] = VisValue;

				FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
				EditInterface.SetAlphaData(ALandscapeProxy::VisibilityLayer, MinX, MinY, MaxX, MaxY,
					VisData.GetData(), 0);
				EditInterface.Flush();
				Info->ForceLayersFullUpdate();

				Session.Log(FString::Printf(TEXT("[OK] sculpt(\"hole\") -> %dx%d region, fill=%s"),
					Width, Height, bFill ? TEXT("true") : TEXT("false")));
				return sol::make_object(Lua, true);
			}
			else if (FMode.Equals(TEXT("erode"), ESearchCase::IgnoreCase))
			{
				// Thermal erosion — slope-based neighbor redistribution
				int32 Iterations = Params.get_or("iterations", 5);
				float Threshold = static_cast<float>(Params.get_or("threshold", 0.5));
				float Strength = static_cast<float>(Params.get_or("strength", 0.3));

				NewData = ExistingData;

				for (int32 Iter = 0; Iter < Iterations; ++Iter)
				{
					bool bChanged = false;
					TArray<uint16> Temp = NewData;

					for (int32 Y = 1; Y < Height - 1; ++Y)
					{
						for (int32 X = 1; X < Width - 1; ++X)
						{
							int32 CI = Y * Width + X;
							float CenterH = LandscapeDataAccess::GetLocalHeight(NewData[CI]);

							// 4-neighbor offsets
							const int32 Offsets[4] = { -1, 1, -Width, Width };
							float SlopeTotal = 0.0f;
							float Slopes[4] = { 0, 0, 0, 0 };

							for (int32 N = 0; N < 4; ++N)
							{
								float NH = LandscapeDataAccess::GetLocalHeight(NewData[CI + Offsets[N]]);
								float Diff = CenterH - NH;
								if (Diff > Threshold)
								{
									Slopes[N] = Diff;
									SlopeTotal += Diff;
								}
							}

							if (SlopeTotal > 0.0f)
							{
								float TotalTransfer = 0.0f;
								for (int32 N = 0; N < 4; ++N)
								{
									if (Slopes[N] > 0.0f)
									{
										float Transfer = Strength * Slopes[N] * (Slopes[N] / SlopeTotal);
										float NH = LandscapeDataAccess::GetLocalHeight(NewData[CI + Offsets[N]]);
										Temp[CI + Offsets[N]] = LandscapeDataAccess::GetTexHeight(NH + Transfer);
										TotalTransfer += Transfer;
									}
								}
								Temp[CI] = LandscapeDataAccess::GetTexHeight(CenterH - TotalTransfer);
								bChanged = true;
							}
						}
					}
					NewData = MoveTemp(Temp);
					if (!bChanged) break;
				}
			}
			else if (FMode.Equals(TEXT("hydraulic"), ESearchCase::IgnoreCase))
			{
				// Hydraulic erosion — water flow + sediment transport
				int32 Iterations = Params.get_or("iterations", 8);
				float RainAmount = static_cast<float>(Params.get_or("rain", 0.01));
				float Solubility = static_cast<float>(Params.get_or("solubility", 0.01));
				float Evaporation = static_cast<float>(Params.get_or("evaporation", 0.5));
				float Capacity = static_cast<float>(Params.get_or("capacity", 0.1));

				int32 Total = Width * Height;
				TArray<float> HeightF; HeightF.SetNum(Total);
				TArray<float> WaterH; WaterH.SetNumZeroed(Total);
				TArray<float> Sediment; Sediment.SetNumZeroed(Total);

				// Convert to float for precision
				NewData = ExistingData;
				for (int32 I = 0; I < Total; ++I)
					HeightF[I] = LandscapeDataAccess::GetLocalHeight(ExistingData[I]);

				for (int32 Iter = 0; Iter < Iterations; ++Iter)
				{
					// Rain
					for (int32 I = 0; I < Total; ++I) WaterH[I] += RainAmount;

					// Dissolve terrain
					for (int32 I = 0; I < Total; ++I)
					{
						float Dissolved = FMath::Min(Solubility * WaterH[I], HeightF[I]);
						HeightF[I] -= Dissolved;
						Sediment[I] += Dissolved;
					}

					// Water flow to lower neighbors (4-neighbor)
					TArray<float> NewWater = WaterH;
					TArray<float> NewSediment = Sediment;
					for (int32 Y = 1; Y < Height - 1; ++Y)
					{
						for (int32 X = 1; X < Width - 1; ++X)
						{
							int32 CI = Y * Width + X;
							float Alt = HeightF[CI] + WaterH[CI];
							const int32 Offsets[4] = { -1, 1, -Width, Width };
							float TotalDiff = 0.0f;
							float Diffs[4] = { 0, 0, 0, 0 };

							for (int32 N = 0; N < 4; ++N)
							{
								float NAlt = HeightF[CI + Offsets[N]] + WaterH[CI + Offsets[N]];
								float D = Alt - NAlt;
								if (D > 0) { Diffs[N] = D; TotalDiff += D; }
							}

							if (TotalDiff > 0.0f && WaterH[CI] > 0.0f)
							{
								float FlowTotal = FMath::Min(WaterH[CI], TotalDiff * 0.5f);
								for (int32 N = 0; N < 4; ++N)
								{
									if (Diffs[N] > 0.0f)
									{
										float Frac = Diffs[N] / TotalDiff;
										float WFlow = FlowTotal * Frac;
										float SFlow = (WaterH[CI] > 0.001f) ? Sediment[CI] * (WFlow / WaterH[CI]) : 0.0f;
										NewWater[CI + Offsets[N]] += WFlow;
										NewSediment[CI + Offsets[N]] += SFlow;
										NewWater[CI] -= WFlow;
										NewSediment[CI] -= SFlow;
									}
								}
							}
						}
					}
					WaterH = MoveTemp(NewWater);
					Sediment = MoveTemp(NewSediment);

					// Evaporation + sediment deposition
					for (int32 I = 0; I < Total; ++I)
					{
						WaterH[I] *= (1.0f - Evaporation);
						float Cap = Capacity * WaterH[I];
						if (Sediment[I] > Cap)
						{
							float Deposit = Sediment[I] - Cap;
							Sediment[I] -= Deposit;
							HeightF[I] += Deposit;
						}
					}
				}

				// Convert back to uint16
				for (int32 I = 0; I < Total; ++I)
					NewData[I] = LandscapeDataAccess::GetTexHeight(HeightF[I]);
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[FAIL] sculpt -> unknown mode '%s' (set|add|noise|smooth|flatten|hole|erode|hydraulic)"), *FMode));
				return sol::lua_nil;
			}

			// Write height data (use explicit edit layer GUID)
			{
				FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
				EditInterface.SetHeightData(MinX, MinY, MaxX, MaxY,
					NewData.GetData(), 0,
					true, nullptr, nullptr, nullptr,
					false, nullptr, nullptr,
					true, true, true);
				EditInterface.Flush();
			}

			// Force merge edit layers so changes are visible immediately
			Info->ForceLayersFullUpdate();

			Session.Log(FString::Printf(TEXT("[OK] sculpt(\"%s\") -> %dx%d region (%d,%d)-(%d,%d)"),
				*FMode, Width, Height, MinX, MinY, MaxX, MaxY));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// paint(params)
		// ================================================================
		LevelObj.set_function("paint", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] paint -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = nullptr;
			{
				int32 Idx = 0;
				for (TActorIterator<ALandscapeProxy> It(W); It; ++It)
				{
					if (Idx == LandscapeIndex) { Target = *It; break; }
					Idx++;
				}
			}
			if (!Target) { Session.Log(TEXT("[FAIL] paint -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] paint -> no landscape info")); return sol::lua_nil; }
			const FGuid EditLayerGuid = GetDefaultLandscapeEditLayerGuid(Info);

			// Check for multi-layer mode (layers={...}) vs single-layer mode (layer="Name")
			sol::optional<sol::table> LayersOpt = Params.get<sol::optional<sol::table>>("layers");
			std::string LayerStr = Params.get_or("layer", std::string());

			if (!LayersOpt.has_value() && LayerStr.empty())
			{
				Session.Log(TEXT("[FAIL] paint -> 'layer' (string) or 'layers' (table) required"));
				return sol::lua_nil;
			}

			// Get region
			sol::optional<sol::table> RegionOpt = Params.get<sol::optional<sol::table>>("region");
			int32 MinX, MinY, MaxX, MaxY;
			if (RegionOpt.has_value())
			{
				sol::table R = RegionOpt.value();
				MinX = R.get_or("x1", 0);
				MinY = R.get_or("y1", 0);
				MaxX = R.get_or("x2", 0);
				MaxY = R.get_or("y2", 0);
			}
			else
			{
				if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
				{
					Session.Log(TEXT("[FAIL] paint -> cannot get landscape extent"));
					return sol::lua_nil;
				}
			}

			int32 Width = MaxX - MinX + 1;
			int32 Height = MaxY - MinY + 1;
			if (Width <= 0 || Height <= 0) { Session.Log(TEXT("[FAIL] paint -> invalid region")); return sol::lua_nil; }

			constexpr int32 MaxPaintDim = 2048;
			if (Width > MaxPaintDim || Height > MaxPaintDim)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] paint -> region %dx%d too large (max %dx%d per call). Use region={x1,y1,x2,y2} to paint in smaller chunks."), Width, Height, MaxPaintDim, MaxPaintDim));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDPaint", "Level Design: Paint Layer"));

			if (LayersOpt.has_value())
			{
				// ---- Multi-layer paint mode ----
				sol::table LayersTable = LayersOpt.value();

				struct FLayerPaintEntry
				{
					ULandscapeLayerInfoObject* LayerInfo;
					uint8 Weight;
					FName Name;
				};
				TArray<FLayerPaintEntry> Entries;

				for (auto& Pair : LayersTable)
				{
					sol::table Entry = Pair.second.as<sol::table>();
					std::string Name = Entry.get_or("name", std::string());
					if (Name.empty()) continue;
					FName LName(NeoLuaStr::ToFString(Name));
					ULandscapeLayerInfoObject* LI = Info->GetLayerInfoByName(LName);
					if (!LI)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] paint -> layer '%s' not found"), *LName.ToString()));
						return sol::lua_nil;
					}
					uint8 W8 = static_cast<uint8>(Entry.get_or("weight", 255));
					Entries.Add({ LI, W8, LName });
				}

				if (Entries.Num() == 0)
				{
					Session.Log(TEXT("[FAIL] paint -> no valid layers in 'layers' table"));
					return sol::lua_nil;
				}

				int32 NumLayers = Info->Layers.Num();
				int32 Stride = Width * NumLayers;
				TArray<uint8> InterleavedData;
				InterleavedData.SetNumZeroed(Width * Height * NumLayers);

				TSet<ULandscapeLayerInfoObject*> DirtyLayers;

				for (const FLayerPaintEntry& E : Entries)
				{
					int32 LayerIndex = Info->GetLayerInfoIndex(E.LayerInfo);
					if (LayerIndex == INDEX_NONE) continue;
					DirtyLayers.Add(E.LayerInfo);

					for (int32 Y = 0; Y < Height; ++Y)
					{
						for (int32 X = 0; X < Width; ++X)
						{
							InterleavedData[Y * Stride + X * NumLayers + LayerIndex] = E.Weight;
						}
					}
				}

				FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
				EditInterface.SetAlphaData(DirtyLayers, MinX, MinY, MaxX, MaxY,
					InterleavedData.GetData(), 0);
				EditInterface.Flush();

				Session.Log(FString::Printf(TEXT("[OK] paint(multi-layer) -> %d layers on %dx%d region"),
					Entries.Num(), Width, Height));
			}
			else
			{
				// ---- Single-layer paint mode (backward compat) ----
				FName LayerName(NeoLuaStr::ToFString(LayerStr));

				ULandscapeLayerInfoObject* LayerInfo = Info->GetLayerInfoByName(LayerName);
				if (!LayerInfo)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] paint -> layer '%s' not found on landscape"), *LayerName.ToString()));
					return sol::lua_nil;
				}

				uint8 Weight = static_cast<uint8>(Params.get_or("weight", 255));

				TArray<uint8> WeightData;
				WeightData.SetNum(Width * Height);
				for (int32 I = 0; I < WeightData.Num(); ++I) WeightData[I] = Weight;

				FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
				EditInterface.SetAlphaData(LayerInfo, MinX, MinY, MaxX, MaxY,
					WeightData.GetData(), 0);
				EditInterface.Flush();

				Session.Log(FString::Printf(TEXT("[OK] paint(\"%s\") -> %dx%d at weight %d"),
					*LayerName.ToString(), Width, Height, Weight));
			}

			// UE 5.8 edit-layer landscapes keep authored alpha maps separate from the
			// final runtime weightmaps. Merge the explicit base edit layer before a
			// readback, save, collision update, or viewport render can consume it.
			Info->ForceLayersFullUpdate();

			return sol::make_object(Lua, true);
		});

		// ================================================================
		// auto_paint(params) — paint by slope/height rules
		// ================================================================
		LevelObj.set_function("auto_paint", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] auto_paint -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = FindLandscapeByIndex(W, LandscapeIndex);
			if (!Target) { Session.Log(TEXT("[FAIL] auto_paint -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] auto_paint -> no landscape info")); return sol::lua_nil; }

			sol::optional<sol::table> LayersOpt = Params.get<sol::optional<sol::table>>("layers");
			if (!LayersOpt.has_value()) { Session.Log(TEXT("[FAIL] auto_paint -> layers table required")); return sol::lua_nil; }
			sol::table LayersTable = LayersOpt.value();

			double NoiseStrength = Params.get_or("noise_strength", 0.1);

			// Parse layer rules
			struct FAutoPaintRule
			{
				ULandscapeLayerInfoObject* LayerInfo;
				FName Name;
				float MinSlope;
				float MaxSlope;
				float MinHeight;
				float MaxHeight;
			};
			TArray<FAutoPaintRule> Rules;

			for (auto& Pair : LayersTable)
			{
				sol::table Entry = Pair.second.as<sol::table>();
				std::string Name = Entry.get_or("name", std::string());
				if (Name.empty()) continue;
				FName LName(NeoLuaStr::ToFString(Name));
				ULandscapeLayerInfoObject* LI = Info->GetLayerInfoByName(LName);
				if (!LI)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] auto_paint -> layer '%s' not found"), *LName.ToString()));
					return sol::lua_nil;
				}
				FAutoPaintRule Rule;
				Rule.LayerInfo = LI;
				Rule.Name = LName;
				Rule.MinSlope = static_cast<float>(Entry.get_or("min_slope", 0.0));
				Rule.MaxSlope = static_cast<float>(Entry.get_or("max_slope", 90.0));
				Rule.MinHeight = static_cast<float>(Entry.get_or("min_height", -99999.0));
				Rule.MaxHeight = static_cast<float>(Entry.get_or("max_height", 99999.0));
				Rules.Add(Rule);
			}

			if (Rules.Num() == 0) { Session.Log(TEXT("[FAIL] auto_paint -> no valid layer rules")); return sol::lua_nil; }

			// Get region
			int32 MinX, MinY, MaxX, MaxY;
			sol::optional<sol::table> RegionOpt = Params.get<sol::optional<sol::table>>("region");
			if (RegionOpt.has_value())
			{
				sol::table R = RegionOpt.value();
				MinX = R.get_or("x1", 0);
				MinY = R.get_or("y1", 0);
				MaxX = R.get_or("x2", 0);
				MaxY = R.get_or("y2", 0);
			}
			else
			{
				if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
				{
					Session.Log(TEXT("[FAIL] auto_paint -> cannot get landscape extent"));
					return sol::lua_nil;
				}
			}

			int32 Width = MaxX - MinX + 1;
			int32 Height = MaxY - MinY + 1;
			if (Width <= 0 || Height <= 0) { Session.Log(TEXT("[FAIL] auto_paint -> invalid region")); return sol::lua_nil; }

			constexpr int32 MaxPaintDim = 2048;
			if (Width > MaxPaintDim || Height > MaxPaintDim)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] auto_paint -> region %dx%d too large (max %dx%d)"), Width, Height, MaxPaintDim, MaxPaintDim));
				return sol::lua_nil;
			}

			// Read height data
			TArray<uint16> HeightData;
			HeightData.SetNum(Width * Height);
			{
				FLandscapeEditDataInterface ReadInterface(Info, FGuid());
				ReadInterface.GetHeightDataFast(MinX, MinY, MaxX, MaxY, HeightData.GetData(), 0);
			}

			// Build interleaved weight data
			int32 NumLayers = Info->Layers.Num();
			int32 Stride = Width * NumLayers;
			TArray<uint8> InterleavedData;
			InterleavedData.SetNumZeroed(Width * Height * NumLayers);

			// Map rules to layer indices
			struct FRuleWithIndex
			{
				FAutoPaintRule Rule;
				int32 LayerIndex;
			};
			TArray<FRuleWithIndex> IndexedRules;
			TSet<ULandscapeLayerInfoObject*> DirtyLayers;
			for (const FAutoPaintRule& R : Rules)
			{
				int32 Idx = Info->GetLayerInfoIndex(R.LayerInfo);
				if (Idx == INDEX_NONE) continue;
				IndexedRules.Add({ R, Idx });
				DirtyLayers.Add(R.LayerInfo);
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAutoPaint", "Level Design: Auto Paint"));

			// For each vertex, compute slope + height, then assign weights
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					int32 Idx = Y * Width + X;
					uint16 CenterH = HeightData[Idx];

					// LandscapeDataAccess returns local height. The public min_height /
					// max_height contract is world-space centimeters, consistent with
					// add("landscape"), sculpt(), and get_heightmap().
					float LocalHeight = (static_cast<float>(CenterH) - 32768.0f) / 128.0f;
					const FVector LandscapeScale = Target->GetActorScale3D();
					const float WorldHeight = LocalHeight * LandscapeScale.Z + Target->GetActorLocation().Z;

					// Compute slope from neighbors (clamp at edges)
					uint16 hL = HeightData[Y * Width + FMath::Max(0, X - 1)];
					uint16 hR = HeightData[Y * Width + FMath::Min(Width - 1, X + 1)];
					uint16 hD = HeightData[FMath::Max(0, Y - 1) * Width + X];
					uint16 hU = HeightData[FMath::Min(Height - 1, Y + 1) * Width + X];
					// Central differences are per landscape vertex. Convert both axes to
					// world-space gradients so non-uniform XY/Z scales remain meaningful.
					const float dXLocal = ((static_cast<float>(hR) - static_cast<float>(hL)) * 0.5f) / 128.0f;
					const float dYLocal = ((static_cast<float>(hU) - static_cast<float>(hD)) * 0.5f) / 128.0f;
					const float GradientX = dXLocal * LandscapeScale.Z / FMath::Max(FMath::Abs(LandscapeScale.X), SMALL_NUMBER);
					const float GradientY = dYLocal * LandscapeScale.Z / FMath::Max(FMath::Abs(LandscapeScale.Y), SMALL_NUMBER);
					float SlopeDeg = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(GradientX * GradientX + GradientY * GradientY)));

					// Compute raw weights per rule
					TArray<float> RawWeights;
					RawWeights.SetNumZeroed(IndexedRules.Num());

					for (int32 RI = 0; RI < IndexedRules.Num(); ++RI)
					{
						const FAutoPaintRule& Rule = IndexedRules[RI].Rule;

						// Check slope range with smooth falloff (5 degree transition)
						float SlopeW = 1.0f;
						constexpr float SlopeFalloff = 5.0f;
						if (SlopeDeg < Rule.MinSlope)
							SlopeW = FMath::Clamp(1.0f - (Rule.MinSlope - SlopeDeg) / SlopeFalloff, 0.0f, 1.0f);
						else if (SlopeDeg > Rule.MaxSlope)
							SlopeW = FMath::Clamp(1.0f - (SlopeDeg - Rule.MaxSlope) / SlopeFalloff, 0.0f, 1.0f);

						// Check height range with smooth falloff (500 unit transition)
						float HeightW = 1.0f;
						constexpr float HeightFalloff = 500.0f;
						if (WorldHeight < Rule.MinHeight)
							HeightW = FMath::Clamp(1.0f - (Rule.MinHeight - WorldHeight) / HeightFalloff, 0.0f, 1.0f);
						else if (WorldHeight > Rule.MaxHeight)
							HeightW = FMath::Clamp(1.0f - (WorldHeight - Rule.MaxHeight) / HeightFalloff, 0.0f, 1.0f);

						float Weight = SlopeW * HeightW;

						// Add noise variation at transitions
						if (NoiseStrength > 0.0 && Weight > 0.01f && Weight < 0.99f)
						{
							float Noise = FMath::PerlinNoise2D(FVector2D(
								(X + MinX) * 0.01f + RI * 17.3f,
								(Y + MinY) * 0.01f + RI * 31.7f));
							Weight += static_cast<float>(NoiseStrength) * Noise;
							Weight = FMath::Clamp(Weight, 0.0f, 1.0f);
						}

						RawWeights[RI] = Weight;
					}

					// Normalize weights so they sum to 255
					float TotalWeight = 0.0f;
					for (float RW : RawWeights) TotalWeight += RW;

					if (TotalWeight > 0.0f)
					{
						for (int32 RI = 0; RI < IndexedRules.Num(); ++RI)
						{
							uint8 ByteWeight = static_cast<uint8>(FMath::Clamp(
								FMath::RoundToInt32(RawWeights[RI] / TotalWeight * 255.0f), 0, 255));
							InterleavedData[Y * Stride + X * NumLayers + IndexedRules[RI].LayerIndex] = ByteWeight;
						}
					}
				}
			}

			const FGuid EditLayerGuid = GetDefaultLandscapeEditLayerGuid(Info);
			FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
			EditInterface.SetAlphaData(DirtyLayers, MinX, MinY, MaxX, MaxY,
				InterleavedData.GetData(), 0);
			EditInterface.Flush();
			Info->ForceLayersFullUpdate();

			Session.Log(FString::Printf(TEXT("[OK] auto_paint -> %d rules on %dx%d region"),
				Rules.Num(), Width, Height));

			sol::table Result = Lua.create_table();
			Result["rules"] = Rules.Num();
			Result["width"] = Width;
			Result["height"] = Height;
			return Result;
		});

		// ================================================================
		// create_landscape_layer(params)
		// ================================================================
		LevelObj.set_function("create_landscape_layer", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] create_landscape_layer -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = FindLandscapeByIndex(W, LandscapeIndex);
			if (!Target) { Session.Log(TEXT("[FAIL] create_landscape_layer -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] create_landscape_layer -> no landscape info")); return sol::lua_nil; }

			std::string NameStr = Params.get_or("name", std::string());
			if (NameStr.empty()) { Session.Log(TEXT("[FAIL] create_landscape_layer -> name required")); return sol::lua_nil; }
			FString LayerName = NeoLuaStr::ToFString(NameStr);

			// Check if layer already exists
			FName FLayerName(*LayerName);
			if (Info->GetLayerInfoByName(FLayerName))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] create_landscape_layer -> layer '%s' already exists"), *LayerName));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDCreateLayer", "Level Design: Create Landscape Layer"));

			// Create the layer info object in a persistent package so it survives editor restart
			std::string PathStr = Params.get_or("path", std::string());
			FString PackagePath = PathStr.empty()
				? FString::Printf(TEXT("/Game/LandscapeLayers/LayerInfo_%s"), *LayerName)
				: FString::Printf(TEXT("%s/LayerInfo_%s"), UTF8_TO_TCHAR(PathStr.c_str()), *LayerName);
			UPackage* Package = CreatePackage(*PackagePath);
			ULandscapeLayerInfoObject* LayerInfo = NewObject<ULandscapeLayerInfoObject>(
				Package, ULandscapeLayerInfoObject::StaticClass(),
				*FString::Printf(TEXT("LayerInfo_%s"), *LayerName), RF_Public | RF_Standalone);

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			// Configure using setter methods (properties are becoming private in 5.7)
			LayerInfo->SetLayerName(FLayerName, false);

			// Blend method
			std::string BlendStr = Params.get_or("blend_method", std::string("alpha"));
			if (BlendStr == "weight")
				LayerInfo->SetBlendMethod(ELandscapeTargetLayerBlendMethod::FinalWeightBlending, false);
			else if (BlendStr == "none")
				LayerInfo->SetBlendMethod(ELandscapeTargetLayerBlendMethod::None, false);
			else
				LayerInfo->SetBlendMethod(ELandscapeTargetLayerBlendMethod::PremultipliedAlphaBlending, false);

			// Optional hardness (use setter for 5.7+ forward compat)
			double Hardness = Params.get_or("hardness", -1.0);
			if (Hardness >= 0.0)
			{
				LayerInfo->SetHardness(static_cast<float>(Hardness), false, EPropertyChangeType::ValueSet);
			}

			// Optional physical material (use setter for 5.7+ forward compat)
			std::string PhysMatStr = Params.get_or("physical_material", std::string());
			if (!PhysMatStr.empty())
			{
				UPhysicalMaterial* PhysMat = NeoLuaAsset::Resolve<UPhysicalMaterial>(NeoLuaStr::ToFString(PhysMatStr));
				if (PhysMat)
				{
					LayerInfo->SetPhysicalMaterial(PhysMat, false);
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[WARN] create_landscape_layer -> physical_material '%s' not found, skipping"),
						UTF8_TO_TCHAR(PhysMatStr.c_str())));
				}
			}
#else
			LayerInfo->LayerName = FLayerName;
			std::string BlendStr = Params.get_or("blend_method", std::string("alpha"));
			Session.Log(TEXT("[WARN] create_landscape_layer -> Landscape layer configuration requires UE 5.7+; blend_method/hardness/physical_material ignored"));
#endif

			// Mark package dirty so the layer info asset gets saved
			LayerInfo->MarkPackageDirty();

			// Register with landscape
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
			Info->CreateTargetLayerSettingsFor(LayerInfo);
#endif
			Info->UpdateLayerInfoMap();

			Session.Log(FString::Printf(TEXT("[OK] create_landscape_layer(\"%s\", blend=%s)"),
				*LayerName, UTF8_TO_TCHAR(BlendStr.c_str())));

			sol::table Result = Lua.create_table();
			Result["name"] = NameStr;
			Result["blend_method"] = BlendStr;
			return Result;
		});

		// ================================================================
		// delete_landscape_layer(params)
		// ================================================================
		LevelObj.set_function("delete_landscape_layer", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] delete_landscape_layer -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = FindLandscapeByIndex(W, LandscapeIndex);
			if (!Target) { Session.Log(TEXT("[FAIL] delete_landscape_layer -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] delete_landscape_layer -> no landscape info")); return sol::lua_nil; }

			std::string NameStr = Params.get_or("name", std::string());
			if (NameStr.empty()) { Session.Log(TEXT("[FAIL] delete_landscape_layer -> name required")); return sol::lua_nil; }
			FName LayerName(NeoLuaStr::ToFString(NameStr));

			ULandscapeLayerInfoObject* LayerInfo = Info->GetLayerInfoByName(LayerName);
			if (!LayerInfo)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] delete_landscape_layer -> layer '%s' not found"), *LayerName.ToString()));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDDeleteLandLayer", "Level Design: Delete Landscape Layer"));
			Info->DeleteLayer(LayerInfo, LayerName);

			Session.Log(FString::Printf(TEXT("[OK] delete_landscape_layer(\"%s\")"), *LayerName.ToString()));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// scatter(params)
		// ================================================================
		LevelObj.set_function("scatter", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] scatter -> no editor world")); return sol::lua_nil; }

			std::string MeshPath = Params.get_or("mesh", std::string());
			if (MeshPath.empty()) { Session.Log(TEXT("[FAIL] scatter -> mesh required")); return sol::lua_nil; }
			UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFString(MeshPath));
			if (!Mesh) { Session.Log(TEXT("[FAIL] scatter -> mesh not found")); return sol::lua_nil; }

			sol::optional<sol::table> RegionOpt = Params.get<sol::optional<sol::table>>("region");
			if (!RegionOpt.has_value()) { Session.Log(TEXT("[FAIL] scatter -> region {x1,y1,x2,y2} required")); return sol::lua_nil; }
			sol::table R = RegionOpt.value();
			double X1 = R.get_or("x1", 0.0);
			double Y1 = R.get_or("y1", 0.0);
			double X2 = R.get_or("x2", 1000.0);
			double Y2 = R.get_or("y2", 1000.0);

			int32 Count = Params.get_or("count", 100);
			double MinScale = Params.get_or("min_scale", 1.0);
			double MaxScale = Params.get_or("max_scale", 1.0);
			bool bAlignToSurface = Params.get_or("align_to_surface", true);
			int32 Seed = Params.get_or("seed", 0);
			bool bAsFoliage = Params.get_or("as_foliage", false);
			if (bAsFoliage && W->IsPartitionedWorld())
			{
				Session.Log(TEXT("[FAIL] scatter -> partitioned worlds require an explicit saved foliage type; use add(\"foliage\")"));
				return sol::lua_nil;
			}

			std::string DistStr = Params.get_or("distribution", std::string("random"));

			FRandomStream RNG(Seed);

			TArray<FTransform> Transforms;
			Transforms.Reserve(Count);

			if (FString(NeoLuaStr::ToFString(DistStr)).Equals(TEXT("grid"), ESearchCase::IgnoreCase))
			{
				int32 GridSize = FMath::Max(1, FMath::CeilToInt32(FMath::Sqrt(static_cast<float>(Count))));
				double StepX = (X2 - X1) / GridSize;
				double StepY = (Y2 - Y1) / GridSize;
				for (int32 GY = 0; GY < GridSize && Transforms.Num() < Count; ++GY)
				{
					for (int32 GX = 0; GX < GridSize && Transforms.Num() < Count; ++GX)
					{
						double PX = X1 + (GX + 0.5) * StepX;
						double PY = Y1 + (GY + 0.5) * StepY;
						// Add jitter
						PX += RNG.FRandRange(-StepX * 0.3, StepX * 0.3);
						PY += RNG.FRandRange(-StepY * 0.3, StepY * 0.3);

						FVector Loc(PX, PY, 50000.0);
						FRotator Rot(0, RNG.FRandRange(0.0f, 360.0f), 0);
						float Scale = RNG.FRandRange(static_cast<float>(MinScale), static_cast<float>(MaxScale));

						if (bAlignToSurface)
						{
							FVector HitLoc, HitNormal;
							if (TraceGround(W, Loc, HitLoc, HitNormal))
								Loc = HitLoc;
							else
								Loc.Z = 0;
						}

						Transforms.Add(FTransform(Rot, Loc, FVector(Scale)));
					}
				}
			}
			else // random (default) or poisson
			{
				for (int32 I = 0; I < Count; ++I)
				{
					double PX = RNG.FRandRange(static_cast<float>(X1), static_cast<float>(X2));
					double PY = RNG.FRandRange(static_cast<float>(Y1), static_cast<float>(Y2));
					FVector Loc(PX, PY, 50000.0);
					FRotator Rot(0, RNG.FRandRange(0.0f, 360.0f), 0);
					float Scale = RNG.FRandRange(static_cast<float>(MinScale), static_cast<float>(MaxScale));

					if (bAlignToSurface)
					{
						FVector HitLoc, HitNormal;
						if (TraceGround(W, Loc, HitLoc, HitNormal))
							Loc = HitLoc;
						else
							Loc.Z = 0;
					}

					Transforms.Add(FTransform(Rot, Loc, FVector(Scale)));
				}
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDScatter", "Level Design: Scatter"));

			if (bAsFoliage)
			{
				AInstancedFoliageActor* IFA = AInstancedFoliageActor::GetInstancedFoliageActorForCurrentLevel(W, true);
				if (!IFA)
				{
					Session.Log(TEXT("[FAIL] scatter -> no foliage actor"));
					return sol::lua_nil;
				}

				// Reuse an existing type for this source mesh, otherwise let
				// AddFoliageType create the actor-owned local type through the same
				// engine lifecycle used by the foliage editor.
				UFoliageType_InstancedStaticMesh* TemplateType = nullptr;
				IFA->ForEachFoliageInfo([&](UFoliageType* FT, FFoliageInfo&) -> bool
				{
					if (UFoliageType_InstancedStaticMesh* FTISM = Cast<UFoliageType_InstancedStaticMesh>(FT))
					{
						if (FTISM->Mesh == Mesh)
						{
							TemplateType = FTISM;
							return false;
						}
					}
					return true;
				});
				if (!TemplateType)
				{
					TemplateType = NewObject<UFoliageType_InstancedStaticMesh>(GetTransientPackage());
					TemplateType->Mesh = Mesh;
				}

				IFA->Modify();
				FFoliageInfo* Info = nullptr;
				UFoliageType* RegisteredType = IFA->AddFoliageType(TemplateType, &Info);
				if (!RegisteredType || !Info)
				{
					Session.Log(TEXT("[FAIL] scatter -> engine failed to register foliage type"));
					return sol::lua_nil;
				}

				TArray<FFoliageInstance> Instances;
				Instances.Reserve(Transforms.Num());
				for (const FTransform& Xform : Transforms)
				{
					FFoliageInstance Inst;
					Inst.Location = Xform.GetLocation();
					Inst.Rotation = Xform.Rotator();
					Inst.DrawScale3D = FVector3f(Xform.GetScale3D());
					Instances.Add(Inst);
				}
				TArray<const FFoliageInstance*> InstancePtrs;
				InstancePtrs.Reserve(Instances.Num());
				for (const FFoliageInstance& Inst : Instances) InstancePtrs.Add(&Inst);
				Info->AddInstances(RegisteredType, InstancePtrs);
				if (!Info->IsInitialized())
				{
					Session.Log(TEXT("[FAIL] scatter -> engine failed to initialize foliage component"));
					return sol::lua_nil;
				}
				Info->Refresh(false, true);

				Session.Log(FString::Printf(TEXT("[OK] scatter -> %d foliage instances of %s"),
					Transforms.Num(), UTF8_TO_TCHAR(MeshPath.c_str())));
			}
			else
			{
				// Create HISM actor
				AActor* ISMActor = W->SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator);
				if (ISMActor)
				{
					ISMActor->SetFlags(RF_Transactional);
					UHierarchicalInstancedStaticMeshComponent* HISM = NewObject<UHierarchicalInstancedStaticMeshComponent>(
						ISMActor, NAME_None, RF_Transactional);
					HISM->SetStaticMesh(Mesh);
					HISM->RegisterComponent();
					ISMActor->SetRootComponent(HISM);
					ISMActor->AddInstanceComponent(HISM);

					// Optimized bulk add: disable auto-rebuild, pre-allocate, then rebuild once
					HISM->bAutoRebuildTreeOnInstanceChanges = false;
					HISM->PreAllocateInstancesMemory(Transforms.Num());
					HISM->AddInstances(Transforms, false/*no indices*/, true/*world space*/, false/*no nav update*/);
					HISM->bAutoRebuildTreeOnInstanceChanges = true;
					HISM->BuildTreeIfOutdated(true/*async*/, true/*force*/);

					std::string LabelStr = Params.get_or("label", std::string());
					if (!LabelStr.empty()) ISMActor->SetActorLabel(NeoLuaStr::ToFString(LabelStr));
					std::string FolderStr = Params.get_or("folder", std::string());
					if (!FolderStr.empty()) ISMActor->SetFolderPath(FName(NeoLuaStr::ToFString(FolderStr)));
				}

				Session.Log(FString::Printf(TEXT("[OK] scatter -> %d HISM instances of %s"),
					Transforms.Num(), UTF8_TO_TCHAR(MeshPath.c_str())));
			}

			sol::table Result = Lua.create_table();
			Result["count"] = Transforms.Num();
			Result["mesh"] = MeshPath;
			return Result;
		});

		// ================================================================
		// import_heightmap(params)
		// ================================================================
		LevelObj.set_function("import_heightmap", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] import_heightmap -> no editor world")); return sol::lua_nil; }

			std::string FileStr = Params.get_or("file", std::string());
			if (FileStr.empty()) { Session.Log(TEXT("[FAIL] import_heightmap -> file path required")); return sol::lua_nil; }
			FString FilePath = NeoLuaStr::ToFString(FileStr);

			if (!FPaths::FileExists(FilePath))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_heightmap -> file not found: %s"), *FilePath));
				return sol::lua_nil;
			}

			// 1. Get heightmap descriptor
			FLandscapeImportDescriptor Descriptor;
			FText Message;
			ELandscapeImportResult DescResult = FLandscapeImportHelper::GetHeightmapImportDescriptor(FilePath, /*bSingleFile=*/true, /*bFlipYAxis=*/false, Descriptor, Message);
			if (DescResult == ELandscapeImportResult::Error)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_heightmap -> descriptor error: %s"), *Message.ToString()));
				return sol::lua_nil;
			}

			if (Descriptor.ImportResolutions.Num() == 0)
			{
				Session.Log(TEXT("[FAIL] import_heightmap -> no valid resolutions in file"));
				return sol::lua_nil;
			}

			int32 FileWidth = Descriptor.ImportResolutions[0].Width;
			int32 FileHeight = Descriptor.ImportResolutions[0].Height;

			// 2. Load height data
			TArray<uint16> HeightData;
			ELandscapeImportResult DataResult = FLandscapeImportHelper::GetHeightmapImportData(Descriptor, /*DescriptorIndex=*/0, HeightData, Message);
			if (DataResult == ELandscapeImportResult::Error)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_heightmap -> data load error: %s"), *Message.ToString()));
				return sol::lua_nil;
			}

			// 3. Optionally resample if user requested different size
			int32 SizeX = FileWidth;
			int32 SizeY = FileHeight;
			if (auto UserSize = Params.get<sol::optional<int>>("size"))
			{
				int32 ReqSize = UserSize.value();
				if (ReqSize > 1 && (ReqSize != FileWidth || ReqSize != FileHeight))
				{
					FLandscapeImportResolution CurrentRes(FileWidth, FileHeight);
					FLandscapeImportResolution RequiredRes(ReqSize, ReqSize);
					TArray<uint16> Resampled;
					FLandscapeImportHelper::TransformHeightmapImportData(HeightData, Resampled, CurrentRes, RequiredRes, ELandscapeImportTransformType::Resample);
					HeightData = MoveTemp(Resampled);
					SizeX = ReqSize;
					SizeY = ReqSize;
				}
			}

			// 4. Auto-calculate optimal component sizes
			int32 QuadsPerSection = 63;
			int32 SectionsPerComponent = 1;
			FIntPoint ComponentCount(0, 0);
			FLandscapeImportHelper::ChooseBestComponentSizeForImport(SizeX, SizeY, QuadsPerSection, SectionsPerComponent, ComponentCount);

			// Adjust size to fit component grid exactly
			int32 ActualWidth = ComponentCount.X * QuadsPerSection * SectionsPerComponent + 1;
			int32 ActualHeight = ComponentCount.Y * QuadsPerSection * SectionsPerComponent + 1;
			if (ActualWidth != SizeX || ActualHeight != SizeY)
			{
				FLandscapeImportResolution CurrentRes(SizeX, SizeY);
				FLandscapeImportResolution RequiredRes(ActualWidth, ActualHeight);
				TArray<uint16> Resampled;
				FLandscapeImportHelper::TransformHeightmapImportData(HeightData, Resampled, CurrentRes, RequiredRes, ELandscapeImportTransformType::Resample);
				HeightData = MoveTemp(Resampled);
				SizeX = ActualWidth;
				SizeY = ActualHeight;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDImportHeightmap", "Level Design: Import Heightmap"));

			// 5. Spawn landscape
			FVector SpawnLocation = FVector::ZeroVector;
			if (auto LocT = Params.get<sol::optional<sol::table>>("location")) SpawnLocation = TableToVector(LocT.value());

			FVector Scale(100.0, 100.0, 100.0);
			if (auto ST = Params.get<sol::optional<sol::table>>("scale")) Scale = TableToVector(ST.value());

			ALandscape* Landscape = W->SpawnActor<ALandscape>(SpawnLocation, FRotator::ZeroRotator);
			if (!Landscape)
			{
				Session.Log(TEXT("[FAIL] import_heightmap -> landscape spawn failed"));
				return sol::lua_nil;
			}

			Landscape->SetActorScale3D(Scale);

			// Apply material
			std::string MatStr = Params.get_or("material", std::string());
			if (!MatStr.empty())
			{
				UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFString(MatStr));
				if (Mat) SetLandscapeMaterialChecked(Landscape, Mat);
			}

			// Auto lighting LOD
			Landscape->StaticLightingLOD = FMath::DivideAndRoundUp(
				FMath::CeilLogTwo((SizeX * SizeY) / (2048 * 2048) + 1), (uint32)2);

			// Import with height data
			FGuid LandscapeGuid = FGuid::NewGuid();
			TMap<FGuid, TArray<uint16>> HeightDataPerLayers;
			HeightDataPerLayers.Add(FGuid(), MoveTemp(HeightData));

			TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayerDataPerLayers;
			MaterialLayerDataPerLayers.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

			Landscape->Import(
				LandscapeGuid,
				0, 0, SizeX - 1, SizeY - 1,
				SectionsPerComponent, QuadsPerSection,
				HeightDataPerLayers, *FilePath,
				MaterialLayerDataPerLayers, ELandscapeImportAlphamapType::Additive,
				TArrayView<const FLandscapeLayer>()
			);

			// 6. Post-import
			ULandscapeInfo* LandscapeInfo = Landscape->GetLandscapeInfo();
			if (LandscapeInfo)
			{
				LandscapeInfo->UpdateLayerInfoMap();
			}

			std::string FolderStr = Params.get_or("folder", std::string());
			if (!FolderStr.empty()) Landscape->SetFolderPath(FName(NeoLuaStr::ToFString(FolderStr)));
			std::string LabelStr = Params.get_or("label", std::string());
			if (!LabelStr.empty()) Landscape->SetActorLabel(NeoLuaStr::ToFString(LabelStr));

			Session.Log(FString::Printf(TEXT("[OK] import_heightmap -> %dx%d from %s, %d components"),
				SizeX, SizeY, *FilePath, ComponentCount.X * ComponentCount.Y));
			return ActorToTable(Lua, Landscape);
		});

		// ================================================================
		// import_weightmap(params)
		// ================================================================
		LevelObj.set_function("import_weightmap", [&Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] import_weightmap -> no editor world")); return sol::lua_nil; }

			std::string FileStr = Params.get_or("file", std::string());
			if (FileStr.empty()) { Session.Log(TEXT("[FAIL] import_weightmap -> file path required")); return sol::lua_nil; }
			FString FilePath = NeoLuaStr::ToFString(FileStr);

			if (!FPaths::FileExists(FilePath))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_weightmap -> file not found: %s"), *FilePath));
				return sol::lua_nil;
			}

			std::string LayerStr = Params.get_or("layer", std::string());
			if (LayerStr.empty()) { Session.Log(TEXT("[FAIL] import_weightmap -> layer name required")); return sol::lua_nil; }
			FName LayerName(NeoLuaStr::ToFString(LayerStr));

			// Find landscape
			int32 LandscapeIndex = Params.get_or("landscape", 0);
			ALandscapeProxy* Target = FindLandscapeByIndex(W, LandscapeIndex);
			if (!Target) { Session.Log(TEXT("[FAIL] import_weightmap -> landscape not found")); return sol::lua_nil; }

			ULandscapeInfo* Info = Target->GetLandscapeInfo();
			if (!Info) Info = Target->CreateLandscapeInfo();
			if (!Info) { Session.Log(TEXT("[FAIL] import_weightmap -> no landscape info")); return sol::lua_nil; }

			ULandscapeLayerInfoObject* LayerInfo = Info->GetLayerInfoByName(LayerName);
			if (!LayerInfo)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_weightmap -> layer '%s' not found on landscape"), *LayerName.ToString()));
				return sol::lua_nil;
			}

			// Get weightmap descriptor
			FLandscapeImportDescriptor Descriptor;
			FText Message;
			ELandscapeImportResult DescResult = FLandscapeImportHelper::GetWeightmapImportDescriptor(FilePath, /*bSingleFile=*/true, /*bFlipYAxis=*/false, LayerName, Descriptor, Message);
			if (DescResult == ELandscapeImportResult::Error)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_weightmap -> descriptor error: %s"), *Message.ToString()));
				return sol::lua_nil;
			}

			if (Descriptor.ImportResolutions.Num() == 0)
			{
				Session.Log(TEXT("[FAIL] import_weightmap -> no valid resolutions in file"));
				return sol::lua_nil;
			}

			// Load weight data
			TArray<uint8> WeightData;
			ELandscapeImportResult DataResult = FLandscapeImportHelper::GetWeightmapImportData(Descriptor, /*DescriptorIndex=*/0, LayerName, WeightData, Message);
			if (DataResult == ELandscapeImportResult::Error)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] import_weightmap -> data load error: %s"), *Message.ToString()));
				return sol::lua_nil;
			}

			int32 FileWidth = Descriptor.ImportResolutions[0].Width;
			int32 FileHeight = Descriptor.ImportResolutions[0].Height;

			// Determine target region
			int32 MinX, MinY, MaxX, MaxY;
			sol::optional<sol::table> RegionOpt = Params.get<sol::optional<sol::table>>("region");
			if (RegionOpt.has_value())
			{
				sol::table R = RegionOpt.value();
				MinX = R.get_or("x1", 0);
				MinY = R.get_or("y1", 0);
				MaxX = R.get_or("x2", 0);
				MaxY = R.get_or("y2", 0);
			}
			else
			{
				if (!Info->GetLandscapeExtent(MinX, MinY, MaxX, MaxY))
				{
					Session.Log(TEXT("[FAIL] import_weightmap -> cannot get landscape extent"));
					return sol::lua_nil;
				}
			}

			int32 RegionWidth = MaxX - MinX + 1;
			int32 RegionHeight = MaxY - MinY + 1;
			if (RegionWidth <= 0 || RegionHeight <= 0)
			{
				Session.Log(TEXT("[FAIL] import_weightmap -> invalid region"));
				return sol::lua_nil;
			}

			// Resample if weight data size doesn't match region
			if (FileWidth != RegionWidth || FileHeight != RegionHeight)
			{
				FLandscapeImportResolution CurrentRes(FileWidth, FileHeight);
				FLandscapeImportResolution RequiredRes(RegionWidth, RegionHeight);
				TArray<uint8> Resampled;
				FLandscapeImportHelper::TransformWeightmapImportData(WeightData, Resampled, CurrentRes, RequiredRes, ELandscapeImportTransformType::Resample);
				WeightData = MoveTemp(Resampled);
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDImportWeightmap", "Level Design: Import Weightmap"));

			const FGuid EditLayerGuid = GetDefaultLandscapeEditLayerGuid(Info);
			FLandscapeEditDataInterface EditInterface(Info, EditLayerGuid);
			EditInterface.SetAlphaData(LayerInfo, MinX, MinY, MaxX, MaxY, WeightData.GetData(), 0);
			EditInterface.Flush();
			Info->ForceLayersFullUpdate();

			Session.Log(FString::Printf(TEXT("[OK] import_weightmap -> layer '%s', %dx%d region from %s"),
				*LayerName.ToString(), RegionWidth, RegionHeight, *FilePath));
			return sol::make_object(Lua, true);
		});

		// ================================================================
		// navigate(verb, params?)
		// ================================================================
		LevelObj.set_function("navigate", [&Session](sol::table /*self*/,
			const std::string& Verb, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] navigate -> no editor world")); return sol::lua_nil; }

			FString FVerb = NeoLuaStr::ToFString(Verb);

			if (FVerb.Equals(TEXT("build"), ESearchCase::IgnoreCase))
			{
				UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(W);
				if (!NavSys) { Session.Log(TEXT("[FAIL] navigate(\"build\") -> no navigation system")); return sol::lua_nil; }
				NavSys->Build();
				Session.Log(TEXT("[OK] navigate(\"build\") -> navigation rebuild triggered"));
				return sol::make_object(Lua, true);
			}

			if (FVerb.Equals(TEXT("rebuild"), ESearchCase::IgnoreCase))
			{
				UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(W);
				if (!NavSys) { Session.Log(TEXT("[FAIL] navigate(\"rebuild\") -> no navigation system")); return sol::lua_nil; }
				NavSys->Build();
				Session.Log(TEXT("[OK] navigate(\"rebuild\") -> full navigation rebuild triggered"));
				return sol::make_object(Lua, true);
			}

			if (FVerb.Equals(TEXT("cancel"), ESearchCase::IgnoreCase))
			{
				UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(W);
				if (!NavSys) { Session.Log(TEXT("[FAIL] navigate(\"cancel\") -> no navigation system")); return sol::lua_nil; }
				NavSys->CancelBuild();
				Session.Log(TEXT("[OK] navigate(\"cancel\") -> build cancelled"));
				return sol::make_object(Lua, true);
			}

			if (FVerb.Equals(TEXT("info"), ESearchCase::IgnoreCase))
			{
				UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(W);
				sol::table R = Lua.create_table();
				R["has_navigation"] = (NavSys != nullptr);
				if (NavSys)
				{
					R["is_building"] = NavSys->IsNavigationBuildInProgress();
					R["is_locked"] = NavSys->IsNavigationBuildingLocked();
				}
				Session.Log(TEXT("[OK] navigate(\"info\")"));
				return R;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] navigate(\"%s\") -> unknown verb (build|rebuild|cancel|info)"), *FVerb));
			return sol::lua_nil;
		});

		// ================================================================
		// partition(verb, params?)
		// ================================================================
		LevelObj.set_function("partition", [&Session](sol::table /*self*/,
			const std::string& Verb, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] partition -> no editor world")); return sol::lua_nil; }

			FString FVerb = NeoLuaStr::ToFString(Verb);

			if (FVerb.Equals(TEXT("enable"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				AWorldSettings* Settings = W->GetWorldSettings();
				if (!Settings) { Session.Log(TEXT("[FAIL] partition(\"enable\") -> no world settings")); return sol::lua_nil; }
				const bool bConvertActors =
					Params.has_value()
						? Params.value().get_or("convert_actors", false)
						: false;
				const bool bHadWorldPartition = W->GetWorldPartition() != nullptr;

				if (!W->PersistentLevel)
				{
					Session.Log(TEXT("[FAIL] partition(\"enable\") -> no persistent level"));
					return sol::lua_nil;
				}

				// Creating WP requires explicit permission to externalize existing actors.
				if (!bHadWorldPartition && !bConvertActors)
				{
					Session.Log(TEXT("[FAIL] partition(\"enable\") -> creating World Partition bulk-converts map actors to external packages; pass {convert_actors=true} to opt in"));
					return sol::lua_nil;
				}

				bool bActorConversionPerformed = false;
				if (bConvertActors)
				{
					W->PersistentLevel->Modify();
					W->PersistentLevel->ConvertAllActorsToPackaging(true);
					bActorConversionPerformed = true;
				}

				UWorldPartition* WP = UWorldPartition::CreateOrRepairWorldPartition(Settings);
				if (WP)
				{
					W->PersistentLevel->MarkPackageDirty();
					W->MarkPackageDirty();

					sol::table Result = Lua.create_table();
					Result["enabled"] = true;
					Result["had_world_partition"] = bHadWorldPartition;
					Result["actor_conversion_requested"] = bConvertActors;
					Result["actor_conversion_performed"] = bActorConversionPerformed;
					Result["using_external_actors"] =
						W->PersistentLevel->IsUsingExternalActors();
					int32 ExternalActorCount = 0;
					for (AActor* Actor : W->PersistentLevel->Actors)
					{
						if (IsValid(Actor) && Actor->IsPackageExternal())
						{
							++ExternalActorCount;
						}
					}
					Result["external_actor_count"] = ExternalActorCount;
					Session.Log(FString::Printf(
						TEXT("[OK] partition(\"enable\") -> world partition enabled, external actors=%d, conversion=%s"),
						ExternalActorCount,
						bActorConversionPerformed ? TEXT("performed") : TEXT("not requested")));
					return Result;
				}
				Session.Log(TEXT("[FAIL] partition(\"enable\") -> creation failed"));
#endif
				return sol::lua_nil;
			}

			if (FVerb.Equals(TEXT("info"), ESearchCase::IgnoreCase))
			{
				sol::table R = Lua.create_table();
				UWorldPartition* WP = W->GetWorldPartition();
				R["enabled"] = (WP != nullptr);
				R["using_external_actors"] =
					W->PersistentLevel
						? W->PersistentLevel->IsUsingExternalActors()
						: false;
				if (WP)
				{
					R["initialized"] = WP->IsInitialized();
					R["streaming_enabled"] = WP->IsStreamingEnabled();
					sol::table GridInfo = WorldPartitionGridInfoToTable(Lua, WP);
					R["runtime_hash_class"] = GridInfo["runtime_hash_class"];
					R["grid_count"] = GridInfo["grid_count"];
					R["grids"] = GridInfo["grids"];

					UDataLayerManager* DLM = WP->GetDataLayerManager();
					if (DLM)
					{
						TArray<UDataLayerInstance*> Layers = DLM->GetDataLayerInstances();
						sol::table LayerList = Lua.create_table();
						int32 Idx = 1;
						for (UDataLayerInstance* DL : Layers)
						{
							if (!DL) continue;
							sol::table Entry = Lua.create_table();
							Entry["name"] = TCHAR_TO_UTF8(*DL->GetDataLayerShortName());
							Entry["type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(DL->GetType()));
							EDataLayerRuntimeState State = DLM->GetDataLayerInstanceRuntimeState(DL);
							Entry["state"] = (State == EDataLayerRuntimeState::Activated) ? "activated" :
								(State == EDataLayerRuntimeState::Loaded) ? "loaded" : "unloaded";
							LayerList[Idx++] = Entry;
						}
						R["data_layers"] = LayerList;
					}
				}
				Session.Log(TEXT("[OK] partition(\"info\")"));
				return R;
			}

			if (FVerb.Equals(TEXT("set_layer_state"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] partition(\"set_layer_state\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"set_layer_state\") -> no world partition")); return sol::lua_nil; }

				UDataLayerManager* DLM = WP->GetDataLayerManager();
				if (!DLM) { Session.Log(TEXT("[FAIL] partition(\"set_layer_state\") -> no data layer manager")); return sol::lua_nil; }

				std::string LayerName = P.get_or("layer", std::string());
				std::string StateStr = P.get_or("state", std::string("activated"));
				bool bRecursive = P.get_or("recursive", false);

				if (LayerName.empty()) { Session.Log(TEXT("[FAIL] partition(\"set_layer_state\") -> layer name required")); return sol::lua_nil; }

				EDataLayerRuntimeState NewState = EDataLayerRuntimeState::Activated;
				if (FString(NeoLuaStr::ToFString(StateStr)).Equals(TEXT("unloaded"), ESearchCase::IgnoreCase))
					NewState = EDataLayerRuntimeState::Unloaded;
				else if (FString(NeoLuaStr::ToFString(StateStr)).Equals(TEXT("loaded"), ESearchCase::IgnoreCase))
					NewState = EDataLayerRuntimeState::Loaded;

				const UDataLayerInstance* Target = DLM->GetDataLayerInstanceFromName(FName(NeoLuaStr::ToFString(LayerName)));
				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"set_layer_state\") -> layer '%s' not found"), UTF8_TO_TCHAR(LayerName.c_str()))); return sol::lua_nil; }

				bool bOK = DLM->SetDataLayerInstanceRuntimeState(Target, NewState, bRecursive);
				if (bOK)
					Session.Log(FString::Printf(TEXT("[OK] partition(\"set_layer_state\") -> %s = %s"), UTF8_TO_TCHAR(LayerName.c_str()), UTF8_TO_TCHAR(StateStr.c_str())));
				else
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"set_layer_state\") -> failed to set %s"), UTF8_TO_TCHAR(LayerName.c_str())));
				return bOK ? sol::make_object(Lua, true) : sol::lua_nil;
			}

			if (FVerb.Equals(TEXT("set_streaming"), ESearchCase::IgnoreCase))
			{
				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"set_streaming\") -> no world partition")); return sol::lua_nil; }

				bool bEnable = Params.has_value() ? Params.value().get_or("enabled", true) : true;
				bool bForce = Params.has_value() ? Params.value().get_or("force", false) : false;

				if (WP->IsStreamingEnabled() == bEnable)
				{
					Session.Log(FString::Printf(TEXT("[OK] partition(\"set_streaming\") -> already %s"), bEnable ? TEXT("enabled") : TEXT("disabled")));
					return sol::make_object(Lua, true);
				}

				// Disabling streaming force-loads every external-actor package on the spot.
				// On large maps that can lock the editor for minutes, so require explicit
				// force=true above a threshold (the editor UI gates the same toggle behind
				// a confirmation dialog).
				if (!bEnable && !bForce)
				{
					int32 ActorDescCount = 0;
					FWorldPartitionHelpers::ForEachActorDescInstance(WP, [&ActorDescCount](const FWorldPartitionActorDescInstance*) { ++ActorDescCount; return true; });
					constexpr int32 MaxActorsWithoutForce = 5000;
					if (ActorDescCount > MaxActorsWithoutForce)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] partition(\"set_streaming\") -> map has %d actors; disabling streaming would force-load all of them and can stall the editor for minutes. Pass force=true to proceed."), ActorDescCount));
						return sol::lua_nil;
					}
				}

				// SetEnableStreaming(false) issues per-package sync flushes while loading the
				// whole map; doing that with async loading already in flight trips
				// check(Result == Complete) in AsyncLoading2.cpp (fatal, not SEH-catchable).
				// Drain in-flight loads first, like the editor does from an idle Slate event.
				if (IsAsyncLoading())
				{
					FlushAsyncLoading();
				}

				WP->SetEnableStreaming(bEnable);
				Session.Log(FString::Printf(TEXT("[OK] partition(\"set_streaming\") -> %s"), bEnable ? TEXT("enabled") : TEXT("disabled")));
				return sol::make_object(Lua, true);
			}

			// ---- configure_grid ----
			if (FVerb.Equals(TEXT("configure_grid"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITORONLY_DATA
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> no world partition")); return sol::lua_nil; }

				const sol::optional<int32> RequestedCellSize =
					P.get<sol::optional<int32>>("cell_size");
				const sol::optional<double> RequestedLoadingRange =
					P.get<sol::optional<double>>("loading_range");
				const sol::optional<bool> RequestedBlockOnSlow =
					P.get<sol::optional<bool>>("block_on_slow_streaming");
				const sol::optional<bool> RequestedDebugDraw =
					P.get<sol::optional<bool>>("debug_draw");
				const FString RequestedGridName = NeoLuaStr::ToFString(
					P.get_or<std::string>("grid_name", ""));

				if (RequestedCellSize.has_value() && RequestedCellSize.value() <= 0)
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> cell_size must be positive"));
					return sol::lua_nil;
				}
				if (RequestedLoadingRange.has_value() && RequestedLoadingRange.value() < 0.0)
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> loading_range cannot be negative"));
					return sol::lua_nil;
				}

				if (UWorldPartitionRuntimeHashSet* HashSet =
					Cast<UWorldPartitionRuntimeHashSet>(WP->RuntimeHash))
				{
					FName DefaultGridName;
					URuntimePartition* MainPartition = nullptr;
					const FName RequestedGrid = RequestedGridName.IsEmpty()
						? NAME_None
						: FName(*RequestedGridName);
					if (!ResolveRuntimeHashSetMainPartition(
						HashSet,
						RequestedGrid,
						DefaultGridName,
						MainPartition))
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] partition(\"configure_grid\") -> RuntimeHashSet grid '%s' has no main partition"),
							RequestedGrid.IsNone() ? TEXT("<default>") : *RequestedGrid.ToString()));
						return sol::lua_nil;
					}

					URuntimePartitionLHGrid* LHGrid =
						Cast<URuntimePartitionLHGrid>(MainPartition);
					if (RequestedCellSize.has_value() && !LHGrid)
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] partition(\"configure_grid\") -> main partition class '%s' has no uniform cell_size"),
							*MainPartition->GetClass()->GetPathName()));
						return sol::lua_nil;
					}
					if (RequestedCellSize.has_value() && RequestedCellSize.value() < 1600)
					{
						Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> UE 5.8 RuntimePartitionLHGrid requires cell_size >= 1600"));
						return sol::lua_nil;
					}

					FProperty* CellSizeProp = LHGrid
						? LHGrid->GetClass()->FindPropertyByName(TEXT("CellSize"))
						: nullptr;
					FNumericProperty* CellSizeNumeric =
						CastField<FNumericProperty>(CellSizeProp);
					if (RequestedCellSize.has_value() && !CellSizeNumeric)
					{
						Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> could not resolve RuntimePartitionLHGrid.CellSize"));
						return sol::lua_nil;
					}

					const FScopedTransaction Tx(
						NSLOCTEXT("AIK", "LDPartHashSetGrid", "Level Design: Configure Runtime Hash Set Grid"));
					HashSet->Modify();
					MainPartition->Modify();

					bool bChanged = false;
					if (RequestedCellSize.has_value())
					{
						void* CellSizePtr =
							CellSizeProp->ContainerPtrToValuePtr<void>(LHGrid);
						CellSizeNumeric->SetIntPropertyValue(
							CellSizePtr,
							static_cast<int64>(RequestedCellSize.value()));
						FPropertyChangedEvent CellSizeChanged(
							CellSizeProp,
							EPropertyChangeType::ValueSet);
						LHGrid->PostEditChangeProperty(CellSizeChanged);
						bChanged = true;
					}
					if (RequestedLoadingRange.has_value())
					{
						MainPartition->LoadingRange =
							FMath::RoundToInt(RequestedLoadingRange.value());
						if (FProperty* LoadingRangeProp =
							MainPartition->GetClass()->FindPropertyByName(TEXT("LoadingRange")))
						{
							FPropertyChangedEvent LoadingRangeChanged(
								LoadingRangeProp,
								EPropertyChangeType::ValueSet);
							MainPartition->PostEditChangeProperty(LoadingRangeChanged);
						}
						bChanged = true;
					}
					if (RequestedBlockOnSlow.has_value())
					{
						MainPartition->bBlockOnSlowStreaming =
							RequestedBlockOnSlow.value();
						if (FProperty* BlockProp =
							MainPartition->GetClass()->FindPropertyByName(TEXT("bBlockOnSlowStreaming")))
						{
							FPropertyChangedEvent BlockChanged(
								BlockProp,
								EPropertyChangeType::ValueSet);
							MainPartition->PostEditChangeProperty(BlockChanged);
						}
						bChanged = true;
					}
					if (RequestedDebugDraw.has_value() && LHGrid)
					{
						if (FBoolProperty* PreviewProp = CastField<FBoolProperty>(
							LHGrid->GetClass()->FindPropertyByName(TEXT("bShowGridPreview"))))
						{
							PreviewProp->SetPropertyValue_InContainer(
								LHGrid,
								RequestedDebugDraw.value());
							FPropertyChangedEvent PreviewChanged(
								PreviewProp,
								EPropertyChangeType::ValueSet);
							LHGrid->PostEditChangeProperty(PreviewChanged);
							bChanged = true;
						}
					}

					if (bChanged)
					{
						HashSet->MarkPackageDirty();
						W->MarkPackageDirty();
					}

					sol::table Readback =
						WorldPartitionGridInfoToTable(Lua, WP);
					Session.Log(FString::Printf(
						TEXT("[OK] partition(\"configure_grid\") -> RuntimeHashSet '%s', cell_size=%d, loading_range=%d"),
						*DefaultGridName.ToString(),
						GetRuntimePartitionLHGridCellSize(LHGrid),
						MainPartition->LoadingRange));
					return Readback;
				}

				if (UWorldPartitionRuntimeSpatialHash* SpatialHash =
					Cast<UWorldPartitionRuntimeSpatialHash>(WP->RuntimeHash))
				{
					// Access the legacy Grids array via reflection (private UPROPERTY).
					FProperty* GridsProp =
						SpatialHash->GetClass()->FindPropertyByName(TEXT("Grids"));
					FArrayProperty* GridsArrayProp =
						CastField<FArrayProperty>(GridsProp);
					if (!GridsProp || !GridsArrayProp)
					{
						Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> cannot resolve legacy spatial-hash Grids"));
						return sol::lua_nil;
					}

					FScriptArrayHelper ArrayHelper(
						GridsArrayProp,
						GridsProp->ContainerPtrToValuePtr<void>(SpatialHash));
					if (ArrayHelper.Num() == 0)
					{
						ArrayHelper.AddValue();
					}

					const FScopedTransaction Tx(
						NSLOCTEXT("AIK", "LDPartGrid", "Level Design: Configure Grid"));
					SpatialHash->Modify();
					FSpatialHashRuntimeGrid* Grid =
						reinterpret_cast<FSpatialHashRuntimeGrid*>(
							ArrayHelper.GetRawPtr(0));

					bool bChanged = false;
					if (RequestedCellSize.has_value())
					{
						Grid->CellSize = RequestedCellSize.value();
						bChanged = true;
					}
					if (RequestedLoadingRange.has_value())
					{
						Grid->LoadingRange =
							static_cast<float>(RequestedLoadingRange.value());
						bChanged = true;
					}
					if (RequestedBlockOnSlow.has_value())
					{
						Grid->bBlockOnSlowStreaming =
							RequestedBlockOnSlow.value();
						bChanged = true;
					}
					if (!RequestedGridName.IsEmpty())
					{
						Grid->GridName = FName(*RequestedGridName);
						bChanged = true;
					}
					if (RequestedDebugDraw.has_value())
					{
						SpatialHash->SetPreviewGrids(RequestedDebugDraw.value());
						bChanged = true;
					}

					if (bChanged)
					{
						FPropertyChangedEvent GridsChangedEvent(
							GridsProp,
							EPropertyChangeType::ValueSet);
						SpatialHash->PostEditChangeProperty(GridsChangedEvent);
						SpatialHash->MarkPackageDirty();
						W->MarkPackageDirty();
					}

					Session.Log(FString::Printf(
						TEXT("[OK] partition(\"configure_grid\") -> SpatialHash '%s', cell_size=%d, loading_range=%.0f"),
						*Grid->GridName.ToString(),
						Grid->CellSize,
						Grid->LoadingRange));
					return WorldPartitionGridInfoToTable(Lua, WP);
				}

				Session.Log(FString::Printf(
					TEXT("[FAIL] partition(\"configure_grid\") -> unsupported runtime hash class '%s'"),
					WP->RuntimeHash
						? *WP->RuntimeHash->GetClass()->GetPathName()
						: TEXT("None")));
				return sol::lua_nil;
#else
				Session.Log(TEXT("[FAIL] partition(\"configure_grid\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- configure_actor ----
			if (FVerb.Equals(TEXT("configure_actor"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_actor\") -> params required"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();
				const FString ActorId = NeoLuaStr::ToFString(
					P.get_or<std::string>("actor", ""));
				if (ActorId.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_actor\") -> actor required"));
					return sol::lua_nil;
				}

				AActor* Actor = FindActorByNameOrLabel(W, ActorId);
				if (!Actor)
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] partition(\"configure_actor\") -> actor '%s' not found"),
						*ActorId));
					return sol::lua_nil;
				}

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP || !WP->RuntimeHash)
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_actor\") -> no initialized world partition"));
					return sol::lua_nil;
				}

				const sol::optional<bool> RequestedSpatial =
					P.get<sol::optional<bool>>("spatially_loaded");
				const sol::optional<std::string> RequestedGridValue =
					P.get<sol::optional<std::string>>("runtime_grid");
				if (!RequestedSpatial.has_value() && !RequestedGridValue.has_value())
				{
					Session.Log(TEXT("[FAIL] partition(\"configure_actor\") -> spatially_loaded or runtime_grid required"));
					return sol::lua_nil;
				}

				const FName RequestedGrid = RequestedGridValue.has_value()
					? FName(*NeoLuaStr::ToFString(RequestedGridValue.value()))
					: Actor->GetRuntimeGrid();
				if (RequestedSpatial.has_value()
					&& RequestedSpatial.value() != Actor->GetIsSpatiallyLoaded()
					&& !Actor->CanChangeIsSpatiallyLoadedFlag())
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] partition(\"configure_actor\") -> actor '%s' does not allow changing spatial loading"),
						*ActorId));
					return sol::lua_nil;
				}
				if (RequestedGridValue.has_value()
					&& !RequestedGrid.IsNone()
					&& !WP->RuntimeHash->IsValidGrid(RequestedGrid, Actor->GetClass()))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] partition(\"configure_actor\") -> runtime grid '%s' is invalid for actor class '%s'"),
						*RequestedGrid.ToString(),
						*Actor->GetClass()->GetPathName()));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(
					NSLOCTEXT("AIK", "LDPartConfigureActor", "Level Design: Configure World Partition Actor"));
				Actor->Modify();
				if (RequestedSpatial.has_value()
					&& RequestedSpatial.value() != Actor->GetIsSpatiallyLoaded())
				{
					Actor->SetIsSpatiallyLoaded(RequestedSpatial.value());
					if (FProperty* SpatialProp = Actor->GetClass()->FindPropertyByName(
						AActor::GetIsSpatiallyLoadedPropertyName()))
					{
						FPropertyChangedEvent Changed(
							SpatialProp,
							EPropertyChangeType::ValueSet);
						Actor->PostEditChangeProperty(Changed);
					}
				}
				if (RequestedGridValue.has_value()
					&& RequestedGrid != Actor->GetRuntimeGrid())
				{
					Actor->SetRuntimeGrid(RequestedGrid);
					if (FProperty* GridProp = Actor->GetClass()->FindPropertyByName(
						AActor::GetRuntimeGridPropertyName()))
					{
						FPropertyChangedEvent Changed(
							GridProp,
							EPropertyChangeType::ValueSet);
						Actor->PostEditChangeProperty(Changed);
					}
				}
				Actor->MarkPackageDirty();
				W->MarkPackageDirty();

				sol::table Result = Lua.create_table();
				Result["name"] = TCHAR_TO_UTF8(*Actor->GetName());
				Result["label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel(false));
				Result["guid"] = TCHAR_TO_UTF8(
					*Actor->GetActorGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
				Result["spatially_loaded"] = Actor->GetIsSpatiallyLoaded();
				Result["runtime_grid"] =
					TCHAR_TO_UTF8(*Actor->GetRuntimeGrid().ToString());
				Result["package_external"] = Actor->IsPackageExternal();
				Result["package"] = Actor->GetPackage()
					? TCHAR_TO_UTF8(*Actor->GetPackage()->GetName())
					: "";
				Session.Log(FString::Printf(
					TEXT("[OK] partition(\"configure_actor\") -> '%s', spatially_loaded=%s, runtime_grid='%s'"),
					*Actor->GetActorLabel(false),
					Actor->GetIsSpatiallyLoaded() ? TEXT("true") : TEXT("false"),
					*Actor->GetRuntimeGrid().ToString()));
				return Result;
#else
				Session.Log(TEXT("[FAIL] partition(\"configure_actor\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- actor_descriptors ----
			if (FVerb.Equals(TEXT("actor_descriptors"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP)
				{
					Session.Log(TEXT("[FAIL] partition(\"actor_descriptors\") -> no world partition"));
					return sol::lua_nil;
				}

				sol::table P = Params.has_value()
					? Params.value()
					: Lua.create_table();
				const FString SingleLabel = NeoLuaStr::ToFString(
					P.get_or<std::string>("label", ""));
				const FString Pattern = NeoLuaStr::ToFString(
					P.get_or<std::string>("pattern", ""));
				const sol::optional<int32> LimitOpt =
					P.get<sol::optional<int32>>("limit");
				const int32 Limit = FMath::Clamp(
					LimitOpt.has_value() ? LimitOpt.value() : 100,
					1,
					1000);

				TArray<FString> RequestedLabels;
				if (!SingleLabel.IsEmpty())
				{
					RequestedLabels.Add(SingleLabel);
				}
				if (const sol::optional<sol::table> LabelsOpt =
					P.get<sol::optional<sol::table>>("labels"))
				{
					for (const auto& Pair : LabelsOpt.value())
					{
						const sol::object Value = Pair.second;
						if (Value.is<std::string>())
						{
							const FString Label =
								NeoLuaStr::ToFString(Value.as<std::string>());
							if (!Label.IsEmpty())
							{
								RequestedLabels.AddUnique(Label);
							}
						}
					}
				}

				struct FActorDescriptorSnapshot
				{
					FString Label;
					FString Name;
					FString Guid;
					FString ClassPath;
					FString Package;
					FString SoftPath;
					FString RuntimeGrid;
					bool bSpatiallyLoaded = false;
					bool bLoaded = false;
					FTransform Transform;
					FBox EditorBounds;
					FBox RuntimeBounds;
					TArray<FName> DataLayers;
				};
				TArray<FActorDescriptorSnapshot> Snapshots;
				FWorldPartitionHelpers::ForEachActorDescInstance<AActor>(
					WP,
					[&](const FWorldPartitionActorDescInstance* Desc)
					{
						if (!Desc || !Desc->IsValid())
						{
							return true;
						}
						const FString Label = Desc->GetActorLabelOrName().ToString();
						bool bLabelMatches = RequestedLabels.IsEmpty();
						for (const FString& Requested : RequestedLabels)
						{
							if (Label.Equals(Requested, ESearchCase::IgnoreCase))
							{
								bLabelMatches = true;
								break;
							}
						}
						if (!bLabelMatches
							|| (!Pattern.IsEmpty()
								&& !Label.Contains(Pattern, ESearchCase::IgnoreCase)))
						{
							return true;
						}

						FActorDescriptorSnapshot& Snapshot =
							Snapshots.AddDefaulted_GetRef();
						Snapshot.Label = Label;
						Snapshot.Name = Desc->GetActorName().ToString();
						Snapshot.Guid = Desc->GetGuid().ToString(
							EGuidFormats::DigitsWithHyphensLower);
						if (UClass* NativeClass = Desc->GetActorNativeClass())
						{
							Snapshot.ClassPath = NativeClass->GetPathName();
						}
						else
						{
							Snapshot.ClassPath = Desc->GetDisplayClassNameString();
						}
						Snapshot.Package = Desc->GetActorPackage().ToString();
						Snapshot.SoftPath = Desc->GetActorSoftPath().ToString();
						Snapshot.RuntimeGrid = Desc->GetRuntimeGrid().ToString();
						Snapshot.bSpatiallyLoaded = Desc->GetIsSpatiallyLoaded();
						Snapshot.bLoaded = Desc->IsLoaded();
						Snapshot.Transform = Desc->GetActorTransform();
						Snapshot.EditorBounds = Desc->GetEditorBounds();
						Snapshot.RuntimeBounds = Desc->GetRuntimeBounds();
						Snapshot.DataLayers = Desc->GetDataLayers();
						return Snapshots.Num() < Limit;
					});
				Snapshots.Sort(
					[](const FActorDescriptorSnapshot& Left,
						const FActorDescriptorSnapshot& Right)
					{
						const int32 LabelCompare = Left.Label.Compare(
							Right.Label,
							ESearchCase::IgnoreCase);
						return LabelCompare == 0
							? Left.Guid < Right.Guid
							: LabelCompare < 0;
					});

				sol::table Descriptors = Lua.create_table();
				for (int32 Index = 0; Index < Snapshots.Num(); ++Index)
				{
					const FActorDescriptorSnapshot& Snapshot = Snapshots[Index];
					sol::table Entry = Lua.create_table();
					Entry["label"] = TCHAR_TO_UTF8(*Snapshot.Label);
					Entry["name"] = TCHAR_TO_UTF8(*Snapshot.Name);
					Entry["guid"] = TCHAR_TO_UTF8(*Snapshot.Guid);
					Entry["class"] = TCHAR_TO_UTF8(*Snapshot.ClassPath);
					Entry["package"] = TCHAR_TO_UTF8(*Snapshot.Package);
					Entry["soft_path"] = TCHAR_TO_UTF8(*Snapshot.SoftPath);
					Entry["runtime_grid"] =
						TCHAR_TO_UTF8(*Snapshot.RuntimeGrid);
					Entry["spatially_loaded"] = Snapshot.bSpatiallyLoaded;
					Entry["loaded"] = Snapshot.bLoaded;
					Entry["transform"] =
						TransformToTable(Lua, Snapshot.Transform);
					Entry["editor_bounds"] =
						BoxToTable(Lua, Snapshot.EditorBounds);
					Entry["runtime_bounds"] =
						BoxToTable(Lua, Snapshot.RuntimeBounds);
					sol::table DataLayers = Lua.create_table();
					for (int32 LayerIndex = 0;
						LayerIndex < Snapshot.DataLayers.Num();
						++LayerIndex)
					{
						DataLayers[LayerIndex + 1] = TCHAR_TO_UTF8(
							*Snapshot.DataLayers[LayerIndex].ToString());
					}
					Entry["data_layers"] = DataLayers;
					Descriptors[Index + 1] = Entry;
				}

				sol::table Result = Lua.create_table();
				Result["count"] = Snapshots.Num();
				Result["descriptors"] = Descriptors;
				Result["limit"] = Limit;
				Session.Log(FString::Printf(
					TEXT("[OK] partition(\"actor_descriptors\") -> %d descriptor(s)"),
					Snapshots.Num()));
				return Result;
#else
				Session.Log(TEXT("[FAIL] partition(\"actor_descriptors\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- runtime_state ----
			if (FVerb.Equals(TEXT("runtime_state"), ESearchCase::IgnoreCase))
			{
				sol::table P = Params.has_value()
					? Params.value()
					: Lua.create_table();
				const FString RequestedWorld = NeoLuaStr::ToFString(
					P.get_or<std::string>("world", "pie"));
				TOptional<int32> PIEInstance;
				if (const sol::optional<int32> PIEInstanceOpt =
					P.get<sol::optional<int32>>("pie_instance"))
				{
					if (PIEInstanceOpt.value() < 0)
					{
						Session.Log(TEXT("[FAIL] partition(\"runtime_state\") -> pie_instance cannot be negative"));
						return sol::lua_nil;
					}
					PIEInstance = PIEInstanceOpt.value();
				}

				UWorld* TargetWorld = nullptr;
				if (RequestedWorld.Equals(TEXT("editor"), ESearchCase::IgnoreCase))
				{
					TargetWorld = W;
				}
				else if (RequestedWorld.Equals(TEXT("pie"), ESearchCase::IgnoreCase))
				{
					TargetWorld =
						UE::NeoStack::Playtest::ResolvePIEWorld(PIEInstance);
					if (!TargetWorld)
					{
						Session.Log(TEXT("[FAIL] partition(\"runtime_state\") -> no matching PIE world; start playtest first"));
						return sol::lua_nil;
					}
				}
				else
				{
					Session.Log(TEXT("[FAIL] partition(\"runtime_state\") -> world must be 'pie' or 'editor'"));
					return sol::lua_nil;
				}

				UWorldPartition* WP = TargetWorld->GetWorldPartition();
				if (!WP || !WP->RuntimeHash)
				{
					Session.Log(TEXT("[FAIL] partition(\"runtime_state\") -> selected world has no initialized world partition"));
					return sol::lua_nil;
				}

				TArray<FString> RequestedLabels;
				if (const sol::optional<sol::table> LabelsOpt =
					P.get<sol::optional<sol::table>>("labels"))
				{
					for (const auto& Pair : LabelsOpt.value())
					{
						const sol::object Value = Pair.second;
						if (Value.is<std::string>())
						{
							const FString Label =
								NeoLuaStr::ToFString(Value.as<std::string>());
							if (!Label.IsEmpty())
							{
								RequestedLabels.AddUnique(Label);
							}
						}
					}
				}
				const FString SingleLabel = NeoLuaStr::ToFString(
					P.get_or<std::string>("label", ""));
				if (!SingleLabel.IsEmpty())
				{
					RequestedLabels.AddUnique(SingleLabel);
				}
				const sol::optional<bool> IncludeCellActorsOpt =
					P.get<sol::optional<bool>>("include_cell_actors");
				const bool bIncludeCellActors =
					IncludeCellActorsOpt.has_value()
						? IncludeCellActorsOpt.value()
						: false;

				struct FCellSnapshot
				{
					FString Name;
					EWorldPartitionRuntimeCellState State =
						EWorldPartitionRuntimeCellState::Unloaded;
					bool bSpatiallyLoaded = false;
					bool bAlwaysLoaded = false;
					FBox Bounds;
					int32 ActorCount = 0;
					TArray<FName> Actors;
				};
				TArray<FCellSnapshot> CellSnapshots;
				int32 UnloadedCount = 0;
				int32 LoadedCount = 0;
				int32 ActivatedCount = 0;
				int32 SpatialCount = 0;
				int32 AlwaysLoadedCount = 0;
				WP->RuntimeHash->ForEachStreamingCells(
					[&](const UWorldPartitionRuntimeCell* Cell)
					{
						if (!Cell)
						{
							return true;
						}
						FCellSnapshot& Snapshot =
							CellSnapshots.AddDefaulted_GetRef();
						Snapshot.Name = Cell->GetDebugName();
						Snapshot.State = Cell->GetCurrentState();
						Snapshot.bSpatiallyLoaded =
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
							Cell->IsSpatiallyLoaded();
#else
							!Cell->IsAlwaysLoaded();
#endif
						Snapshot.bAlwaysLoaded = Cell->IsAlwaysLoaded();
						Snapshot.Bounds = Cell->GetCellBounds();
#if WITH_EDITOR
						Snapshot.ActorCount = Cell->GetActorCount();
						if (bIncludeCellActors)
						{
							Snapshot.Actors = Cell->GetActors();
							Snapshot.Actors.Sort(FNameLexicalLess());
						}
#endif
						switch (Snapshot.State)
						{
						case EWorldPartitionRuntimeCellState::Unloaded:
							++UnloadedCount;
							break;
						case EWorldPartitionRuntimeCellState::Loaded:
							++LoadedCount;
							break;
						case EWorldPartitionRuntimeCellState::Activated:
							++ActivatedCount;
							break;
						default:
							break;
						}
						SpatialCount += Snapshot.bSpatiallyLoaded ? 1 : 0;
						AlwaysLoadedCount += Snapshot.bAlwaysLoaded ? 1 : 0;
						return true;
					});
				CellSnapshots.Sort(
					[](const FCellSnapshot& Left, const FCellSnapshot& Right)
					{
						return Left.Name < Right.Name;
					});

				sol::table Cells = Lua.create_table();
				for (int32 Index = 0; Index < CellSnapshots.Num(); ++Index)
				{
					const FCellSnapshot& Snapshot = CellSnapshots[Index];
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*Snapshot.Name);
					Entry["state"] =
						TCHAR_TO_UTF8(WorldPartitionCellStateName(Snapshot.State));
					Entry["spatially_loaded"] = Snapshot.bSpatiallyLoaded;
					Entry["always_loaded"] = Snapshot.bAlwaysLoaded;
					Entry["bounds"] = BoxToTable(Lua, Snapshot.Bounds);
					Entry["actor_count"] = Snapshot.ActorCount;
					if (bIncludeCellActors)
					{
						sol::table Actors = Lua.create_table();
						for (int32 ActorIndex = 0;
							ActorIndex < Snapshot.Actors.Num();
							++ActorIndex)
						{
							Actors[ActorIndex + 1] = TCHAR_TO_UTF8(
								*Snapshot.Actors[ActorIndex].ToString());
						}
						Entry["actors"] = Actors;
					}
					Cells[Index + 1] = Entry;
				}

				UWorldPartitionSubsystem* Subsystem =
					TargetWorld->GetSubsystem<UWorldPartitionSubsystem>();
				TArray<FWorldPartitionStreamingSource> StreamingSources =
					WP->GetStreamingSources();
				StreamingSources.Sort(
					[](const FWorldPartitionStreamingSource& Left,
						const FWorldPartitionStreamingSource& Right)
					{
						return Left.Name.LexicalLess(Right.Name);
					});

				sol::table Sources = Lua.create_table();
				for (int32 Index = 0; Index < StreamingSources.Num(); ++Index)
				{
					const FWorldPartitionStreamingSource& Source =
						StreamingSources[Index];
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*Source.Name.ToString());
					Entry["location"] = VectorToTable(Lua, Source.Location);
					Entry["rotation"] = RotatorToTable(Lua, Source.Rotation);
					Entry["target_state"] =
						Source.TargetState == EStreamingSourceTargetState::Activated
							? "activated"
							: "loaded";
					Entry["priority"] = static_cast<int32>(Source.Priority);
					Entry["block_on_slow_loading"] =
						Source.bBlockOnSlowLoading;
					Entry["remote"] = Source.bRemote;
					Entry["shape_count"] = Source.Shapes.Num();
					sol::table TargetGrids = Lua.create_table();
					TArray<FName> SortedTargetGrids =
						Source.TargetGrids.Array();
					SortedTargetGrids.Sort(FNameLexicalLess());
					for (int32 GridIndex = 0;
						GridIndex < SortedTargetGrids.Num();
						++GridIndex)
					{
						TargetGrids[GridIndex + 1] = TCHAR_TO_UTF8(
							*SortedTargetGrids[GridIndex].ToString());
					}
					Entry["target_grids"] = TargetGrids;
					Sources[Index + 1] = Entry;
				}

				sol::table RequestedActors = Lua.create_table();
				for (int32 LabelIndex = 0;
					LabelIndex < RequestedLabels.Num();
					++LabelIndex)
				{
					const FString& RequestedLabel =
						RequestedLabels[LabelIndex];
					AActor* Match =
						FindActorByNameOrLabel(TargetWorld, RequestedLabel);
					sol::table Entry = Lua.create_table();
					Entry["label"] = TCHAR_TO_UTF8(*RequestedLabel);
					Entry["present"] = IsValid(Match);
					if (IsValid(Match))
					{
						Entry["name"] = TCHAR_TO_UTF8(*Match->GetName());
						Entry["class"] =
							TCHAR_TO_UTF8(*Match->GetClass()->GetPathName());
						Entry["location"] =
							VectorToTable(Lua, Match->GetActorLocation());
						Entry["hidden"] = Match->IsHidden();
						Entry["collision_enabled"] =
							Match->GetActorEnableCollision();
					}
					RequestedActors[LabelIndex + 1] = Entry;
				}

				sol::table DataLayers = Lua.create_table();
				if (UDataLayerManager* DataLayerManager =
					WP->GetDataLayerManager())
				{
					TArray<UDataLayerInstance*> Instances =
						DataLayerManager->GetDataLayerInstances();
					Instances.Sort([](const UDataLayerInstance& Left,
						const UDataLayerInstance& Right)
					{
						return Left.GetDataLayerShortName()
							< Right.GetDataLayerShortName();
					});
					int32 DataLayerIndex = 1;
					for (int32 Index = 0; Index < Instances.Num(); ++Index)
					{
						const UDataLayerInstance* Instance = Instances[Index];
						if (!Instance)
						{
							continue;
						}
						const EDataLayerRuntimeState RequestedState =
							DataLayerManager->GetDataLayerInstanceRuntimeState(Instance);
						const EDataLayerRuntimeState EffectiveState =
							DataLayerManager->GetDataLayerInstanceEffectiveRuntimeState(Instance);
						sol::table Entry = Lua.create_table();
						Entry["name"] = TCHAR_TO_UTF8(
							*static_cast<const UObject*>(Instance)->GetName());
						Entry["short_name"] =
							TCHAR_TO_UTF8(*Instance->GetDataLayerShortName());
						Entry["type"] =
							TCHAR_TO_UTF8(*UEnum::GetValueAsString(Instance->GetType()));
						Entry["initial_state"] = TCHAR_TO_UTF8(
							DataLayerRuntimeStateName(Instance->GetInitialRuntimeState()));
						Entry["requested_state"] = TCHAR_TO_UTF8(
							DataLayerRuntimeStateName(RequestedState));
						Entry["effective_state"] = TCHAR_TO_UTF8(
							DataLayerRuntimeStateName(EffectiveState));
						Entry["loaded"] =
							EffectiveState != EDataLayerRuntimeState::Unloaded;
						Entry["activated"] =
							EffectiveState == EDataLayerRuntimeState::Activated;
						if (const UDataLayerAsset* Asset = Instance->GetAsset())
						{
							Entry["asset"] = TCHAR_TO_UTF8(*Asset->GetPathName());
						}
						DataLayers[DataLayerIndex++] = Entry;
					}
				}

				sol::table Counts = Lua.create_table();
				Counts["total"] = CellSnapshots.Num();
				Counts["unloaded"] = UnloadedCount;
				Counts["loaded"] = LoadedCount;
				Counts["activated"] = ActivatedCount;
				Counts["spatial"] = SpatialCount;
				Counts["always_loaded"] = AlwaysLoadedCount;

				sol::table Result = Lua.create_table();
				Result["world_type"] =
					TCHAR_TO_UTF8(GetWorldTypeName(TargetWorld->WorldType));
				Result["map"] = TCHAR_TO_UTF8(
					*TargetWorld->GetOutermost()->GetName());
				Result["runtime_hash_class"] = TCHAR_TO_UTF8(
					*WP->RuntimeHash->GetClass()->GetPathName());
				Result["streaming_completed"] =
					Subsystem ? Subsystem->IsStreamingCompleted() : false;
				Result["source_count"] = StreamingSources.Num();
				Result["sources"] = Sources;
				Result["cell_count"] = CellSnapshots.Num();
				Result["cells"] = Cells;
				Result["counts"] = Counts;
				Result["actors"] = RequestedActors;
				Result["data_layers"] = DataLayers;
				Session.Log(FString::Printf(
					TEXT("[OK] partition(\"runtime_state\") -> %d cells, %d sources, complete=%s"),
					CellSnapshots.Num(),
					StreamingSources.Num(),
					(Subsystem && Subsystem->IsStreamingCompleted())
						? TEXT("true")
						: TEXT("false")));
				return Result;
			}

			// ---- create_layer ----
			if (FVerb.Equals(TEXT("create_layer"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				std::string NameStr = P.get_or("name", std::string());
				if (NameStr.empty()) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> name required")); return sol::lua_nil; }

				std::string TypeStr = P.get_or("type", std::string("runtime"));
				EDataLayerType DLType = EDataLayerType::Runtime;
				if (FString(NeoLuaStr::ToFString(TypeStr)).Equals(TEXT("editor"), ESearchCase::IgnoreCase))
					DLType = EDataLayerType::Editor;
				EDataLayerRuntimeState InitialState = EDataLayerRuntimeState::Unloaded;
				const FString InitialStateString = NeoLuaStr::ToFString(
					P.get_or<std::string>("initial_state", "unloaded"));
				if (InitialStateString.Equals(TEXT("loaded"), ESearchCase::IgnoreCase))
				{
					InitialState = EDataLayerRuntimeState::Loaded;
				}
				else if (InitialStateString.Equals(TEXT("activated"), ESearchCase::IgnoreCase))
				{
					InitialState = EDataLayerRuntimeState::Activated;
				}
				else if (!InitialStateString.Equals(TEXT("unloaded"), ESearchCase::IgnoreCase))
				{
					Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> initial_state must be unloaded, loaded, or activated"));
					return sol::lua_nil;
				}
				FString AssetName = NeoLuaStr::ToFString(NameStr);
				const FString RequestedPath = NeoLuaStr::ToFString(
					P.get_or<std::string>("path", ""));
				FString PackagePath = RequestedPath.IsEmpty()
					? FString::Printf(TEXT("/Game/DataLayers/%s"), *AssetName)
					: RequestedPath;
				if (!PackagePath.StartsWith(TEXT("/Game/"))
					|| !FPackageName::IsValidLongPackageName(PackagePath)
					|| FPackageName::GetLongPackageAssetName(PackagePath) != AssetName)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"create_layer\") -> path must be a valid /Game package ending in '%s': %s"), *AssetName, *PackagePath));
					return sol::lua_nil;
				}
				if (FPackageName::DoesPackageExist(PackagePath))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"create_layer\") -> asset package already exists: %s"), *PackagePath));
					return sol::lua_nil;
				}

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> no world partition")); return sol::lua_nil; }
				// Creating AWorldDataLayers can itself mutate the level. Validate the
				// engine invariant first so failure remains completely side-effect free.
				if (!W->PersistentLevel || !W->PersistentLevel->IsUsingExternalObjects())
				{
					Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> Data Layer instances require external actor/object packaging. Call partition(\"enable\", {convert_actors=true}), save, and reopen the map first."));
					return sol::lua_nil;
				}

				AWorldDataLayers* WDL = W->PersistentLevel->GetWorldDataLayers();
				if (!WDL)
				{
					WDL = AWorldDataLayers::Create(W);
					if (!WDL) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> failed to create WorldDataLayers")); return sol::lua_nil; }
				}
				// AWorldDataLayers::AddDataLayerInstance has a hard engine check for
				// external objects in UE 5.8. Keep a defensive check on the owning
				// level before creating the asset so no orphan can be left behind.
				if (!WDL->GetLevel() || !WDL->GetLevel()->IsUsingExternalObjects())
				{
					Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> Data Layer instances require external actor/object packaging. Call partition(\"enable\", {convert_actors=true}), save, and reopen the map first."));
					return sol::lua_nil;
				}

				// 1. Create the UDataLayerAsset at the requested package path.
				UPackage* Pkg = CreatePackage(*PackagePath);
				if (!Pkg) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> failed to create package")); return sol::lua_nil; }
				if (!Session.EnsurePackageEditable(Pkg, TEXT("create Data Layer asset"), true))
				{
					return sol::lua_nil;
				}

				UDataLayerAsset* DLAsset = NewObject<UDataLayerAsset>(Pkg, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
				if (!DLAsset) { Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> failed to create DataLayerAsset")); return sol::lua_nil; }

				DLAsset->SetType(DLType);
				DLAsset->OnCreated();
				FAssetRegistryModule::AssetCreated(DLAsset);
				DLAsset->MarkPackageDirty();

				// 2. Create the instance in the world's AWorldDataLayers.
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDPartCreateLayer", "Level Design: Create Data Layer"));
				WDL->Modify();

				UDataLayerInstanceWithAsset* NewInstance = WDL->CreateDataLayer<UDataLayerInstanceWithAsset>(DLAsset);
				if (!NewInstance) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"create_layer\") -> failed to create instance for '%s'"), *AssetName)); return sol::lua_nil; }
				NewInstance->Modify();
				if (!SetDataLayerInitialRuntimeState(NewInstance, InitialState))
				{
					Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> could not set InitialRuntimeState on this engine version"));
					return sol::lua_nil;
				}
				NewInstance->MarkPackageDirty();
				W->MarkPackageDirty();

				sol::table Result = Lua.create_table();
				Result["created"] = true;
				Result["name"] = TCHAR_TO_UTF8(*AssetName);
				Result["path"] = TCHAR_TO_UTF8(*PackagePath);
				Result["type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(DLType));
				Result["initial_state"] = TCHAR_TO_UTF8(
					DataLayerRuntimeStateName(InitialState));
				Session.Log(FString::Printf(TEXT("[OK] partition(\"create_layer\") -> '%s' at '%s' (%s, initial=%s)"), *AssetName, *PackagePath, *UEnum::GetValueAsString(DLType), DataLayerRuntimeStateName(InitialState)));
				return Result;
#else
				Session.Log(TEXT("[FAIL] partition(\"create_layer\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- delete_layer ----
			if (FVerb.Equals(TEXT("delete_layer"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				// Accept layer name via table: partition("delete_layer", {name="LayerName"})
				FString LayerName;
				if (Params.has_value())
				{
					auto NameOpt = Params.value().get<sol::optional<std::string>>("name");
					if (NameOpt.has_value())
						LayerName = NeoLuaStr::ToFStringOpt(NameOpt);
				}
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] partition(\"delete_layer\") -> {name=\"LayerName\"} required")); return sol::lua_nil; }

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"delete_layer\") -> no world partition")); return sol::lua_nil; }

				UDataLayerManager* DLM = WP->GetDataLayerManager();
				if (!DLM) { Session.Log(TEXT("[FAIL] partition(\"delete_layer\") -> no data layer manager")); return sol::lua_nil; }

				// Find the instance by short name
				UDataLayerInstance* Target = nullptr;
				DLM->ForEachDataLayerInstance([&](UDataLayerInstance* DL) -> bool
				{
					if (DL && DL->GetDataLayerShortName().Equals(LayerName, ESearchCase::IgnoreCase))
					{
						Target = DL;
						return false; // stop
					}
					return true;
				});

				if (!Target)
				{
					// Also try by instance name
					const UDataLayerInstance* ConstTarget = DLM->GetDataLayerInstanceFromName(FName(*LayerName));
					Target = const_cast<UDataLayerInstance*>(ConstTarget);
				}

				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"delete_layer\") -> layer '%s' not found"), *LayerName)); return sol::lua_nil; }

				AWorldDataLayers* WDL = Target->GetOuterWorldDataLayers();
				if (!WDL) { Session.Log(TEXT("[FAIL] partition(\"delete_layer\") -> no WorldDataLayers")); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDPartDelLayer", "Level Design: Delete Data Layer"));
				WDL->Modify();
				bool bOK = WDL->RemoveDataLayer(Target);

				if (bOK)
					Session.Log(FString::Printf(TEXT("[OK] partition(\"delete_layer\") -> removed '%s'"), *LayerName));
				else
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"delete_layer\") -> failed to remove '%s'"), *LayerName));
				return bOK ? sol::make_object(Lua, true) : sol::lua_nil;
#else
				Session.Log(TEXT("[FAIL] partition(\"delete_layer\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- add_to_layer ----
			if (FVerb.Equals(TEXT("add_to_layer"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				std::string ActorStr = P.get_or("actor", std::string());
				std::string LayerStr = P.get_or("layer", std::string());
				if (ActorStr.empty()) { Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> actor required")); return sol::lua_nil; }
				if (LayerStr.empty()) { Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> layer required")); return sol::lua_nil; }

				AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(ActorStr));
				if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"add_to_layer\") -> actor '%s' not found"), UTF8_TO_TCHAR(ActorStr.c_str()))); return sol::lua_nil; }

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> no world partition")); return sol::lua_nil; }

				UDataLayerManager* DLM = WP->GetDataLayerManager();
				if (!DLM) { Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> no data layer manager")); return sol::lua_nil; }

				// Find layer by short name or instance name
				FString FLayerName = NeoLuaStr::ToFString(LayerStr);
				UDataLayerInstance* Target = nullptr;
				DLM->ForEachDataLayerInstance([&](UDataLayerInstance* DL) -> bool
				{
					if (DL && DL->GetDataLayerShortName().Equals(FLayerName, ESearchCase::IgnoreCase))
					{
						Target = DL;
						return false;
					}
					return true;
				});
				if (!Target)
				{
					const UDataLayerInstance* ConstTarget = DLM->GetDataLayerInstanceFromName(FName(*FLayerName));
					Target = const_cast<UDataLayerInstance*>(ConstTarget);
				}
				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"add_to_layer\") -> layer '%s' not found"), *FLayerName)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDPartAddToLayer", "Level Design: Add Actor to Data Layer"));
				Actor->Modify();
				bool bOK = Actor->AddDataLayer(Target);
				if (bOK)
				{
					Actor->FixupDataLayers();
					Session.Log(FString::Printf(TEXT("[OK] partition(\"add_to_layer\") -> '%s' added to '%s'"), UTF8_TO_TCHAR(ActorStr.c_str()), *FLayerName));
				}
				else
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"add_to_layer\") -> failed to add '%s' to '%s'"), UTF8_TO_TCHAR(ActorStr.c_str()), *FLayerName));
				return bOK ? sol::make_object(Lua, true) : sol::lua_nil;
#else
				Session.Log(TEXT("[FAIL] partition(\"add_to_layer\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- remove_from_layer ----
			if (FVerb.Equals(TEXT("remove_from_layer"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> params required")); return sol::lua_nil; }
				sol::table P = Params.value();

				std::string ActorStr = P.get_or("actor", std::string());
				std::string LayerStr = P.get_or("layer", std::string());
				if (ActorStr.empty()) { Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> actor required")); return sol::lua_nil; }
				if (LayerStr.empty()) { Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> layer required")); return sol::lua_nil; }

				AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(ActorStr));
				if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"remove_from_layer\") -> actor '%s' not found"), UTF8_TO_TCHAR(ActorStr.c_str()))); return sol::lua_nil; }

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> no world partition")); return sol::lua_nil; }

				UDataLayerManager* DLM = WP->GetDataLayerManager();
				if (!DLM) { Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> no data layer manager")); return sol::lua_nil; }

				FString FLayerName = NeoLuaStr::ToFString(LayerStr);
				UDataLayerInstance* Target = nullptr;
				DLM->ForEachDataLayerInstance([&](UDataLayerInstance* DL) -> bool
				{
					if (DL && DL->GetDataLayerShortName().Equals(FLayerName, ESearchCase::IgnoreCase))
					{
						Target = DL;
						return false;
					}
					return true;
				});
				if (!Target)
				{
					const UDataLayerInstance* ConstTarget = DLM->GetDataLayerInstanceFromName(FName(*FLayerName));
					Target = const_cast<UDataLayerInstance*>(ConstTarget);
				}
				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"remove_from_layer\") -> layer '%s' not found"), *FLayerName)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDPartRemoveFromLayer", "Level Design: Remove Actor from Data Layer"));
				Actor->Modify();
				bool bOK = Actor->RemoveDataLayer(Target);
				if (bOK)
				{
					Actor->FixupDataLayers();
					Session.Log(FString::Printf(TEXT("[OK] partition(\"remove_from_layer\") -> '%s' removed from '%s'"), UTF8_TO_TCHAR(ActorStr.c_str()), *FLayerName));
				}
				else
					Session.Log(FString::Printf(TEXT("[FAIL] partition(\"remove_from_layer\") -> failed to remove '%s' from '%s'"), UTF8_TO_TCHAR(ActorStr.c_str()), *FLayerName));
				return bOK ? sol::make_object(Lua, true) : sol::lua_nil;
#else
				Session.Log(TEXT("[FAIL] partition(\"remove_from_layer\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			// ---- get_layer_actors ----
			if (FVerb.Equals(TEXT("get_layer_actors"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				// Accept layer name via table: partition("get_layer_actors", {name="LayerName"})
				FString LayerName;
				if (Params.has_value())
				{
					auto NameOpt = Params.value().get<sol::optional<std::string>>("name");
					if (NameOpt.has_value())
						LayerName = NeoLuaStr::ToFStringOpt(NameOpt);
				}
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] partition(\"get_layer_actors\") -> {name=\"LayerName\"} required")); return sol::lua_nil; }

				UWorldPartition* WP = W->GetWorldPartition();
				if (!WP) { Session.Log(TEXT("[FAIL] partition(\"get_layer_actors\") -> no world partition")); return sol::lua_nil; }

				UDataLayerManager* DLM = WP->GetDataLayerManager();
				if (!DLM) { Session.Log(TEXT("[FAIL] partition(\"get_layer_actors\") -> no data layer manager")); return sol::lua_nil; }

				// Find the layer
				const UDataLayerInstance* Target = nullptr;
				DLM->ForEachDataLayerInstance([&](UDataLayerInstance* DL) -> bool
				{
					if (DL && DL->GetDataLayerShortName().Equals(LayerName, ESearchCase::IgnoreCase))
					{
						Target = DL;
						return false;
					}
					return true;
				});
				if (!Target)
					Target = DLM->GetDataLayerInstanceFromName(FName(*LayerName));

				if (!Target) { Session.Log(FString::Printf(TEXT("[FAIL] partition(\"get_layer_actors\") -> layer '%s' not found"), *LayerName)); return sol::lua_nil; }

				// Find the DataLayerAsset for this instance to match against actor DataLayerAssets
				const UDataLayerAsset* TargetAsset = Target->GetAsset();

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (TActorIterator<AActor> It(W); It; ++It)
				{
					AActor* A = *It;
					if (!A) continue;

					// Check if this actor is in the target data layer
					bool bInLayer = false;
					if (TargetAsset)
					{
						TArray<const UDataLayerAsset*> ActorAssets = A->GetDataLayerAssets();
						for (const UDataLayerAsset* Asset : ActorAssets)
						{
							if (Asset == TargetAsset)
							{
								bInLayer = true;
								break;
							}
						}
					}

					// Also check via instance names
					if (!bInLayer)
					{
						TArray<FName> InstanceNames = A->GetDataLayerInstanceNames();
						for (const FName& N : InstanceNames)
						{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
							if (N == Target->GetFName())
#else
							if (N == Target->GetDataLayerFName())
#endif
							{
								bInLayer = true;
								break;
							}
						}
					}

					if (bInLayer)
					{
						sol::table Entry = Lua.create_table();
						Entry["label"] = TCHAR_TO_UTF8(*A->GetActorLabel());
						Entry["name"] = TCHAR_TO_UTF8(*A->GetName());
						Entry["class"] = TCHAR_TO_UTF8(*A->GetClass()->GetName());
						Result[Idx++] = Entry;
					}
				}

				Session.Log(FString::Printf(TEXT("[OK] partition(\"get_layer_actors\") -> %d actors in '%s'"), Idx - 1, *LayerName));
				return Result;
#else
				Session.Log(TEXT("[FAIL] partition(\"get_layer_actors\") -> editor-only feature"));
				return sol::lua_nil;
#endif
			}

			Session.Log(FString::Printf(TEXT("[FAIL] partition(\"%s\") -> unknown verb (enable|info|set_layer_state|set_streaming|configure_grid|configure_actor|actor_descriptors|runtime_state|create_layer|delete_layer|add_to_layer|remove_from_layer|get_layer_actors)"), *FVerb));
			return sol::lua_nil;
		});

		// ================================================================
		// edit_layer(verb, params) — landscape edit layers (5.6+)
		// ================================================================
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
		LevelObj.set_function("edit_layer", [&Session](sol::table /*self*/,
			const std::string& Verb, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FVerb = NeoLuaStr::ToFString(Verb);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] edit_layer -> no editor world")); return sol::lua_nil; }

			int32 LandscapeIndex = 0;
			FString LayerName;
			if (Params.has_value())
			{
				LandscapeIndex = Params.value().get_or("landscape", 0);
				if (auto V = Params.value().get<sol::optional<std::string>>("name"))
					LayerName = NeoLuaStr::ToFStringOpt(V);
			}

			// Find the ALandscape actor (not just ALandscapeProxy — edit layers are on ALandscape)
			ALandscape* Landscape = nullptr;
			{
				int32 Idx = 0;
				for (TActorIterator<ALandscape> It(W); It; ++It)
				{
					if (Idx == LandscapeIndex) { Landscape = *It; break; }
					Idx++;
				}
			}
			if (!Landscape)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] edit_layer -> ALandscape at index %d not found"), LandscapeIndex));
				return sol::lua_nil;
			}

			// ---- list ----
			if (FVerb.Equals(TEXT("list"), ESearchCase::IgnoreCase))
			{
				TArray<ULandscapeEditLayerBase*> EditLayers = Landscape->GetEditLayers();
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (ULandscapeEditLayerBase* Layer : EditLayers)
				{
					if (!Layer) continue;
					sol::table Entry = Lua.create_table();
					Entry["name"] = std::string(TCHAR_TO_UTF8(*Layer->GetName().ToString()));
					Entry["visible"] = Layer->IsVisible();
					Entry["locked"] = Layer->IsLocked();
					Entry["heightmap_alpha"] = Layer->GetAlphaForTargetType(ELandscapeToolTargetType::Heightmap);
					Entry["weightmap_alpha"] = Layer->GetAlphaForTargetType(ELandscapeToolTargetType::Weightmap);
					Entry["guid"] = std::string(TCHAR_TO_UTF8(*Layer->GetGuid().ToString()));
					Result[Idx++] = Entry;
				}
				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"list\") -> %d layers"), Idx - 1));
				return Result;
			}

			// ---- create ----
			if (FVerb.Equals(TEXT("create"), ESearchCase::IgnoreCase))
			{
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] edit_layer(\"create\") -> name required")); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDCreateEditLayer", "Level Design: Create Edit Layer"));
				Landscape->Modify();
				int32 NewIndex = Landscape->CreateLayer(FName(*LayerName), ULandscapeEditLayer::StaticClass(), /*bIgnoreLayerCountLimit=*/ true);
				if (NewIndex < 0)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"create\", \"%s\") -> CreateLayer failed"), *LayerName));
					return sol::lua_nil;
				}

				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"create\", \"%s\") -> index %d"), *LayerName, NewIndex));
				sol::table Result = Lua.create_table();
				Result["index"] = NewIndex;
				Result["name"] = std::string(TCHAR_TO_UTF8(*LayerName));
				return Result;
			}

			// ---- delete ----
			if (FVerb.Equals(TEXT("delete"), ESearchCase::IgnoreCase))
			{
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] edit_layer(\"delete\") -> name required")); return sol::lua_nil; }

				ULandscapeEditLayerBase* Layer = Landscape->GetEditLayer(FName(*LayerName));
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"delete\", \"%s\") -> layer not found"), *LayerName));
					return sol::lua_nil;
				}

				// Find index for this layer
				TArray<ULandscapeEditLayerBase*> EditLayers = Landscape->GetEditLayers();
				int32 FoundIndex = INDEX_NONE;
				for (int32 i = 0; i < EditLayers.Num(); ++i)
				{
					if (EditLayers[i] == Layer) { FoundIndex = i; break; }
				}
				if (FoundIndex == INDEX_NONE)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"delete\", \"%s\") -> could not find layer index"), *LayerName));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDDeleteEditLayer", "Level Design: Delete Edit Layer"));
				Landscape->Modify();
				bool bDeleted = Landscape->DeleteLayer(FoundIndex);
				if (!bDeleted)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"delete\", \"%s\") -> DeleteLayer failed"), *LayerName));
					return sol::lua_nil;
				}

				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"delete\", \"%s\")"), *LayerName));
				return sol::make_object(Lua, true);
			}

			// ---- set_visibility ----
			if (FVerb.Equals(TEXT("set_visibility"), ESearchCase::IgnoreCase))
			{
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_visibility\") -> name required")); return sol::lua_nil; }
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_visibility\") -> params required")); return sol::lua_nil; }

				ULandscapeEditLayerBase* Layer = Landscape->GetEditLayer(FName(*LayerName));
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"set_visibility\", \"%s\") -> layer not found"), *LayerName));
					return sol::lua_nil;
				}

				bool bVisible = Params.value().get_or("visible", true);
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDEditLayerVis", "Level Design: Set Edit Layer Visibility"));
				Layer->SetVisible(bVisible, /*bModify=*/ true);

				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"set_visibility\", \"%s\", %s)"), *LayerName, bVisible ? TEXT("true") : TEXT("false")));
				return sol::make_object(Lua, true);
			}

			// ---- set_locked ----
			if (FVerb.Equals(TEXT("set_locked"), ESearchCase::IgnoreCase))
			{
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_locked\") -> name required")); return sol::lua_nil; }
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_locked\") -> params required")); return sol::lua_nil; }

				ULandscapeEditLayerBase* Layer = Landscape->GetEditLayer(FName(*LayerName));
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"set_locked\", \"%s\") -> layer not found"), *LayerName));
					return sol::lua_nil;
				}

				bool bLocked = Params.value().get_or("locked", false);
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDEditLayerLock", "Level Design: Set Edit Layer Locked"));
				Layer->SetLocked(bLocked, /*bModify=*/ true);

				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"set_locked\", \"%s\", %s)"), *LayerName, bLocked ? TEXT("true") : TEXT("false")));
				return sol::make_object(Lua, true);
			}

			// ---- set_alpha ----
			if (FVerb.Equals(TEXT("set_alpha"), ESearchCase::IgnoreCase))
			{
				if (LayerName.IsEmpty()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_alpha\") -> name required")); return sol::lua_nil; }
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] edit_layer(\"set_alpha\") -> params required")); return sol::lua_nil; }

				ULandscapeEditLayerBase* Layer = Landscape->GetEditLayer(FName(*LayerName));
				if (!Layer)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"set_alpha\", \"%s\") -> layer not found"), *LayerName));
					return sol::lua_nil;
				}

				sol::table P = Params.value();
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDEditLayerAlpha", "Level Design: Set Edit Layer Alpha"));
				TArray<FString> Changes;

				if (auto V = P.get<sol::optional<double>>("heightmap_alpha"))
				{
					Layer->SetAlphaForTargetType(ELandscapeToolTargetType::Heightmap, static_cast<float>(V.value()), /*bModify=*/ true, EPropertyChangeType::ValueSet);
					Changes.Add(FString::Printf(TEXT("heightmap_alpha=%.2f"), V.value()));
				}
				if (auto V = P.get<sol::optional<double>>("weightmap_alpha"))
				{
					Layer->SetAlphaForTargetType(ELandscapeToolTargetType::Weightmap, static_cast<float>(V.value()), /*bModify=*/ true, EPropertyChangeType::ValueSet);
					Changes.Add(FString::Printf(TEXT("weightmap_alpha=%.2f"), V.value()));
				}

				if (Changes.Num() == 0)
				{
					Session.Log(TEXT("[FAIL] edit_layer(\"set_alpha\") -> specify heightmap_alpha and/or weightmap_alpha"));
					return sol::lua_nil;
				}

				Session.Log(FString::Printf(TEXT("[OK] edit_layer(\"set_alpha\", \"%s\") -> %s"), *LayerName, *FString::Join(Changes, TEXT(", "))));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] edit_layer(\"%s\") -> unknown verb (list|create|delete|set_visibility|set_locked|set_alpha)"), *FVerb));
			return sol::lua_nil;
		});
#else
		LevelObj.set_function("edit_layer", [&Session](sol::table /*self*/,
			const std::string& /*Verb*/, sol::optional<sol::table> /*Params*/, sol::this_state S) -> sol::object
		{
			Session.Log(TEXT("[FAIL] edit_layer -> requires UE 5.6+"));
			return sol::lua_nil;
		});
#endif // ENGINE_MINOR_VERSION >= 6

		// ================================================================
		// hlod(verb) — HLOD generation
		// ================================================================
		LevelObj.set_function("hlod", [&Session](sol::table /*self*/,
			const std::string& Verb, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FVerb = NeoLuaStr::ToFString(Verb);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] hlod -> no editor world")); return sol::lua_nil; }

			// ---- build ----
			if (FVerb.Equals(TEXT("build"), ESearchCase::IgnoreCase))
			{
				bool bSuccess = FEditorBuildUtils::EditorBuild(W, FBuildOptions::BuildHierarchicalLOD, /*bAllowLightingDialog=*/ false);
				if (bSuccess)
				{
					Session.Log(TEXT("[OK] hlod(\"build\") -> HLOD build completed"));
					return sol::make_object(Lua, true);
				}
				else
				{
					Session.Log(TEXT("[FAIL] hlod(\"build\") -> HLOD build failed or was canceled"));
					return sol::lua_nil;
				}
			}

			// ---- info ----
			if (FVerb.Equals(TEXT("info"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();

				// Count HLOD actors in the world
				int32 HLODActorCount = 0;
				for (TActorIterator<AActor> It(W); It; ++It)
				{
					AActor* Actor = *It;
					if (Actor && Actor->GetClass()->GetName().Contains(TEXT("HLOD")))
					{
						HLODActorCount++;
					}
				}
				Result["hlod_actor_count"] = HLODActorCount;
				Result["world"] = std::string(TCHAR_TO_UTF8(*W->GetName()));

				Session.Log(FString::Printf(TEXT("[OK] hlod(\"info\") -> %d HLOD actors"), HLODActorCount));
				return Result;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] hlod(\"%s\") -> unknown verb (build|info)"), *FVerb));
			return sol::lua_nil;
		});

		Session.Log(FString::Printf(TEXT("[OK] open_level() -> %s"), *World->GetName()));
		return LevelObj;
	});
}

// ============================================================================
// Layer Management (standalone functions)
// ============================================================================

static void BindLayerManagement(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// list_layers() -> array of layer names
	Lua.set_function("list_layers", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] list_layers -> subsystem not available")); return sol::lua_nil; }

		TArray<FName> LayerNames;
		Layers->AddAllLayerNamesTo(LayerNames);

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < LayerNames.Num(); i++)
			Result[i + 1] = std::string(TCHAR_TO_UTF8(*LayerNames[i].ToString()));

		Session.Log(FString::Printf(TEXT("[OK] list_layers -> %d layers"), LayerNames.Num()));
		return Result;
	});

	// create_layer(name) -> true/nil
	Lua.set_function("create_layer", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] create_layer -> ULayersSubsystem not available. Retry from an editor world.")); return sol::lua_nil; }

		const FString LayerNameString = NeoLuaStr::ToFString(Name).TrimStartAndEnd();
		if (LayerNameString.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] create_layer -> name is required"));
			return sol::lua_nil;
		}

		FName LayerName(*LayerNameString);
		ULayer* NewLayer = Layers->CreateLayer(LayerName);
		if (!NewLayer) { Session.Log(FString::Printf(TEXT("[FAIL] create_layer(\"%s\") -> failed. Check that the layer name is unique (layers cannot share names) and not empty."), *LayerName.ToString())); return sol::lua_nil; }

		Session.Log(FString::Printf(TEXT("[OK] create_layer(\"%s\")"), *LayerName.ToString()));
		return sol::make_object(LuaView, true);
	});

	// delete_layer(name) -> true/nil
	Lua.set_function("delete_layer", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] delete_layer -> subsystem not available")); return sol::lua_nil; }

		FName LayerName(NeoLuaStr::ToFString(Name));
		ULayer* ExistingLayer = nullptr;
		if (!Layers->TryGetLayer(LayerName, ExistingLayer))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] delete_layer(\"%s\") -> layer not found"), *LayerName.ToString()));
			return sol::lua_nil;
		}

		Layers->DeleteLayer(LayerName);

		Session.Log(FString::Printf(TEXT("[OK] delete_layer(\"%s\")"), *LayerName.ToString()));
		return sol::make_object(LuaView, true);
	});

	// add_actor_to_layer(actor_name, layer_name) -> true/nil
	Lua.set_function("add_actor_to_layer", [&Session](const std::string& ActorName, const std::string& LayerName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] add_actor_to_layer -> no editor world")); return sol::lua_nil; }

		AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(ActorName));
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] add_actor_to_layer -> actor \"%s\" not found"), UTF8_TO_TCHAR(ActorName.c_str()))); return sol::lua_nil; }

		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] add_actor_to_layer -> subsystem not available")); return sol::lua_nil; }

		const FString LayerNameString = NeoLuaStr::ToFString(LayerName).TrimStartAndEnd();
		if (LayerNameString.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] add_actor_to_layer -> layer name is required"));
			return sol::lua_nil;
		}

		if (!Actor->SupportsLayers())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add_actor_to_layer(\"%s\", \"%s\") -> actor does not support legacy Layers in this world (WorldType=%s, LevelPartitioned=%s)"),
				UTF8_TO_TCHAR(ActorName.c_str()),
				*LayerNameString,
				GetWorldTypeName(W->WorldType),
				Actor->GetLevel() && Actor->GetLevel()->bIsPartitioned ? TEXT("true") : TEXT("false")));
			return sol::lua_nil;
		}

		FName FLayerName(*LayerNameString);
		bool bSuccess = Layers->AddActorToLayer(Actor, FLayerName);
		if (!bSuccess) { Session.Log(FString::Printf(TEXT("[FAIL] add_actor_to_layer(\"%s\", \"%s\") -> failed"), UTF8_TO_TCHAR(ActorName.c_str()), *FLayerName.ToString())); return sol::lua_nil; }

		Session.Log(FString::Printf(TEXT("[OK] add_actor_to_layer(\"%s\", \"%s\")"), UTF8_TO_TCHAR(ActorName.c_str()), *FLayerName.ToString()));
		return sol::make_object(LuaView, true);
	});

	// remove_actor_from_layer(actor_name, layer_name) -> true/nil
	Lua.set_function("remove_actor_from_layer", [&Session](const std::string& ActorName, const std::string& LayerName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] remove_actor_from_layer -> no editor world")); return sol::lua_nil; }

		AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(ActorName));
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] remove_actor_from_layer -> actor \"%s\" not found"), UTF8_TO_TCHAR(ActorName.c_str()))); return sol::lua_nil; }

		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] remove_actor_from_layer -> subsystem not available")); return sol::lua_nil; }

		const FString LayerNameString = NeoLuaStr::ToFString(LayerName).TrimStartAndEnd();
		if (LayerNameString.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] remove_actor_from_layer -> layer name is required"));
			return sol::lua_nil;
		}

		if (!Actor->SupportsLayers())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] remove_actor_from_layer(\"%s\", \"%s\") -> actor does not support legacy Layers in this world (WorldType=%s, LevelPartitioned=%s)"),
				UTF8_TO_TCHAR(ActorName.c_str()),
				*LayerNameString,
				GetWorldTypeName(W->WorldType),
				Actor->GetLevel() && Actor->GetLevel()->bIsPartitioned ? TEXT("true") : TEXT("false")));
			return sol::lua_nil;
		}

		FName FLayerName(*LayerNameString);
		bool bSuccess = Layers->RemoveActorFromLayer(Actor, FLayerName);
		if (!bSuccess) { Session.Log(FString::Printf(TEXT("[FAIL] remove_actor_from_layer(\"%s\", \"%s\") -> failed"), UTF8_TO_TCHAR(ActorName.c_str()), *FLayerName.ToString())); return sol::lua_nil; }

		Session.Log(FString::Printf(TEXT("[OK] remove_actor_from_layer(\"%s\", \"%s\")"), UTF8_TO_TCHAR(ActorName.c_str()), *FLayerName.ToString()));
		return sol::make_object(LuaView, true);
	});

	// get_actors_in_layer(layer_name) -> array of actor labels
	Lua.set_function("get_actors_in_layer", [&Session](const std::string& LayerName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULayersSubsystem* Layers = NeoLuaSubsystem::GetEditor<ULayersSubsystem>();
		if (!Layers) { Session.Log(TEXT("[FAIL] get_actors_in_layer -> subsystem not available")); return sol::lua_nil; }

		FName FLayerName(NeoLuaStr::ToFString(LayerName));
		TArray<AActor*> Actors = Layers->GetActorsFromLayer(FLayerName);

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < Actors.Num(); i++)
		{
			if (Actors[i])
				Result[i + 1] = std::string(TCHAR_TO_UTF8(*Actors[i]->GetActorLabel()));
		}

		Session.Log(FString::Printf(TEXT("[OK] get_actors_in_layer(\"%s\") -> %d actors"), *FLayerName.ToString(), Actors.Num()));
		return Result;
	});
}

// ============================================================================
// Actor Property Reading (reflection-based, matches configure's write side)
// ============================================================================

static FProperty* ResolveActorPropertyTarget(AActor* Actor, const FString& PropertyName, UObject*& OutTarget)
{
	OutTarget = Actor;
	if (!Actor)
	{
		return nullptr;
	}

	if (FProperty* Property = NeoLuaProperty::FindPropertyByName(Actor->GetClass(), PropertyName))
	{
		return Property;
	}

	if (USceneComponent* Root = Actor->GetRootComponent())
	{
		if (FProperty* Property = NeoLuaProperty::FindPropertyByName(Root->GetClass(), PropertyName))
		{
			OutTarget = Root;
			return Property;
		}
	}
	return nullptr;
}

static void BindActorPropertyReading(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// get_actor_properties(actor_name, opts?) -> array of {name, type, value, category}
	// opts can be: filter string, or table {filter?, all?, changed_only?}
	// changed_only=true (default) compares against CDO to only return modified properties
	Lua.set_function("get_actor_properties", [&Session](const std::string& Name,
		sol::optional<sol::object> Opts,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] get_actor_properties -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(Name);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] get_actor_properties(\"%s\") -> not found"), *ActorId)); return sol::lua_nil; }

		// Parse options
		FString FFilter;
		bool bAll = false;
		bool bChangedOnly = false; // default: show all properties so agent can discover them

		if (Opts.has_value())
		{
			if (Opts.value().is<std::string>())
			{
				// Simple filter string
				FFilter = NeoLuaStr::ToFString(Opts.value().as<std::string>());
			}
			else if (Opts.value().is<sol::table>())
			{
				sol::table T = Opts.value().as<sol::table>();
				if (auto V = T.get<sol::optional<std::string>>("filter")) FFilter = NeoLuaStr::ToFStringOpt(V);
				bAll = T.get_or("all", false);
				bChangedOnly = T.get_or("changed_only", false);
			}
			else if (Opts.value().is<bool>())
			{
				// Boolean second arg is shorthand for {all=...}
				bAll = Opts.value().as<bool>();
			}
		}

		// Get CDO for comparison if changed_only
		UObject* CDO = bChangedOnly ? Actor->GetClass()->GetDefaultObject() : nullptr;

		sol::table Result = LuaView.create_table();
		int32 Index = 1;

		for (TFieldIterator<FProperty> PropIt(Actor->GetClass()); PropIt; ++PropIt)
		{
			FProperty* Property = *PropIt;
			if (Property->HasAnyPropertyFlags(CPF_Deprecated)) continue;
			if (!bAll && !Property->HasAnyPropertyFlags(CPF_Edit)) continue;
			if (bAll && Property->HasAnyPropertyFlags(CPF_Transient)) continue;

			FString PropName = Property->GetName();
			if (!FFilter.IsEmpty() && !PropName.Contains(FFilter, ESearchCase::IgnoreCase)) continue;

			// Compare against CDO — skip if identical
			if (CDO)
			{
				if (Property->Identical_InContainer(Actor, CDO))
					continue;
			}

			FString Type = NeoStackToolUtils::GetPropertyTypeName(Property);
			FString Value = NeoStackToolUtils::GetPropertyValueAsString(Actor, Property, Actor);
			FString Category = Property->GetMetaData(TEXT("Category"));
			if (Category.IsEmpty()) Category = TEXT("Default");

			if (Value.Len() > 200) Value = Value.Left(197) + TEXT("...");

			sol::table Entry = LuaView.create_table();
			Entry["name"] = TCHAR_TO_UTF8(*PropName);
			Entry["type"] = TCHAR_TO_UTF8(*Type);
			Entry["value"] = TCHAR_TO_UTF8(*Value);
			Entry["category"] = TCHAR_TO_UTF8(*Category);
			Result[Index++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] get_actor_properties(\"%s\", %s%s) -> %d properties"),
			*ActorId, FFilter.IsEmpty() ? TEXT("*") : *FFilter,
			bChangedOnly ? TEXT(", changed_only") : TEXT(""), Index - 1));
		return Result;
	});

	// get_actor_property(actor_name, property_name) -> value string
	// Reads a single property value from a level actor
	Lua.set_function("get_actor_property", [&Session](const std::string& Name,
		const std::string& PropertyName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] get_actor_property -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(Name);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] get_actor_property(\"%s\") -> not found"), *ActorId)); return sol::lua_nil; }

		FString FProp = NeoLuaStr::ToFString(PropertyName);

		// Try actor first, then root component fallback
		FProperty* Property = PropertyAccessUtil::FindPropertyByName(FName(*FProp), Actor->GetClass());
		UObject* Target = Actor;
		if (!Property)
		{
			// Case-insensitive fallback on actor
			for (TFieldIterator<FProperty> PropIt(Actor->GetClass()); PropIt; ++PropIt)
			{
				if (PropIt->GetName().Equals(FProp, ESearchCase::IgnoreCase))
				{
					Property = *PropIt;
					break;
				}
			}
		}
		if (!Property)
		{
			// Try root component
			if (USceneComponent* Root = Actor->GetRootComponent())
			{
				Property = PropertyAccessUtil::FindPropertyByName(FName(*FProp), Root->GetClass());
				if (Property) Target = Root;
				if (!Property)
				{
					for (TFieldIterator<FProperty> PropIt(Root->GetClass()); PropIt; ++PropIt)
					{
						if (PropIt->GetName().Equals(FProp, ESearchCase::IgnoreCase))
						{
							Property = *PropIt;
							Target = Root;
							break;
						}
					}
				}
			}
		}

		if (!Property)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] get_actor_property(\"%s\", \"%s\") -> property not found"), *ActorId, *FProp));
			return sol::lua_nil;
		}

		FString Value = NeoStackToolUtils::GetPropertyValueAsString(Target, Property, Target);
		Session.Log(FString::Printf(TEXT("[OK] get_actor_property(\"%s\", \"%s\") = \"%s\""),
			*ActorId, *FProp, *Value));
		return sol::make_object(LuaView, std::string(TCHAR_TO_UTF8(*Value)));
	});

	// set_actor_property(actor_name, property_name, value) -> ok, details
	// This is intentionally a single-property atomic mutation. UE's FScopedTransaction::Cancel
	// discards an undo record but does not restore already-written values, so a batch API would
	// need an explicit per-property snapshot/restore protocol to promise clean rollback.
	Lua.set_function("set_actor_property", [&Session](const std::string& Name,
		const std::string& PropertyName, sol::object Value, sol::this_state S) -> std::tuple<bool, sol::table>
	{
		sol::state_view LuaView(S);
		sol::table Details = LuaView.create_table();
		Details["success"] = false;

		UWorld* W = GetEditorWorld();
		if (!W)
		{
			Details["status"] = "no_editor_world";
			Details["error"] = "no editor world";
			Session.Log(TEXT("[FAIL] set_actor_property -> no editor world"));
			return { false, Details };
		}

		const FString ActorId = NeoLuaStr::ToFString(Name);
		Details["actor"] = TCHAR_TO_UTF8(*ActorId);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor)
		{
			Details["status"] = "actor_not_found";
			Details["error"] = "actor not found";
			Session.Log(FString::Printf(TEXT("[FAIL] set_actor_property(\"%s\") -> actor not found"), *ActorId));
			return { false, Details };
		}

		const FString RequestedProperty = NeoLuaStr::ToFString(PropertyName);
		Details["property"] = TCHAR_TO_UTF8(*RequestedProperty);
		UObject* Target = nullptr;
		FProperty* Property = ResolveActorPropertyTarget(Actor, RequestedProperty, Target);
		if (!Property || !Target)
		{
			Details["status"] = "property_not_found";
			Details["error"] = "property not found on actor or root component";
			Session.Log(FString::Printf(TEXT("[FAIL] set_actor_property(\"%s\", \"%s\") -> property not found on actor or root component"),
				*ActorId, *RequestedProperty));
			return { false, Details };
		}

		if (!Value.is<std::string>() && !Value.is<bool>() && !Value.is<double>())
		{
			Details["status"] = "unsupported_value_type";
			Details["error"] = "value must be a string, boolean, or number; use UE exported text for arrays and structs";
			Session.Log(FString::Printf(TEXT("[FAIL] set_actor_property(\"%s\", \"%s\") -> value must be a string, boolean, or number"),
				*ActorId, *RequestedProperty));
			return { false, Details };
		}

		const FString TextValue = NeoLuaPin::SolToString(Value);
		Details["requested_value"] = TCHAR_TO_UTF8(*TextValue);
		Details["resolved_property"] = TCHAR_TO_UTF8(*Property->GetName());
		Details["target"] = Target == Actor ? "actor" : "root_component";
		Details["target_class"] = TCHAR_TO_UTF8(*Target->GetClass()->GetName());

		// Own-transaction rule: inside a Lua segment this verb is nested in
		// the segment transaction; a bare Cancel() would discard the caller's
		// whole record (UTransBuffer::Cancel, EditorTransaction.cpp:1411-1445).
		FNeoOwnedScopedTransaction Transaction(FText::FromString(TEXT("AIK: set_actor_property")));

		FString Error;
		if (!NeoLuaProperty::PatchPropertyValueFromString(
			Property, Target, TextValue, /*bEnableInlineEditConditionToggle=*/true, Error))
		{
			// PatchPropertyValueFromString parses into scratch and commits only after parsing
			// succeeds, so failure leaves both the property and its inline toggle unchanged;
			// a nested caller has nothing to compensate.
			Transaction.CancelIfOwned();
			Details["status"] = "write_failed";
			Details["error"] = TCHAR_TO_UTF8(*Error);
			Session.Log(FString::Printf(TEXT("[FAIL] set_actor_property(\"%s\", \"%s\") -> %s"),
				*ActorId, *RequestedProperty, *Error));
			return { false, Details };
		}

		const FString StoredValue = NeoStackToolUtils::GetPropertyValueAsString(Target, Property, Target);
		Target->MarkPackageDirty();
		Details["success"] = true;
		Details["status"] = "updated";
		Details["stored_value"] = TCHAR_TO_UTF8(*StoredValue);
		Session.Log(FString::Printf(TEXT("[OK] set_actor_property(\"%s\", \"%s\") = \"%s\" (stored: \"%s\", target: %s)"),
			*ActorId, *RequestedProperty, *TextValue, *StoredValue,
			Target == Actor ? TEXT("actor") : TEXT("root component")));
		return { true, Details };
	});

	// get_component_properties(actor_name, component_name, filter?, all?) -> array of {name, type, value, category}
	// Reads ALL UProperties on a specific component of a level actor
	// get_component_properties(actor_name, comp_name, opts?) -> array of {name, type, value, category}
	// opts: filter string, or table {filter?, all?, changed_only?}
	// changed_only=true (default) compares against CDO to only return modified properties
	Lua.set_function("get_component_properties", [&Session](const std::string& ActorName,
		const std::string& CompName, sol::optional<sol::object> Opts,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] get_component_properties -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] get_component_properties(\"%s\") -> actor not found"), *ActorId)); return sol::lua_nil; }

		FString FCompName = NeoLuaStr::ToFString(CompName);
		UActorComponent* FoundComp = nullptr;
		TArray<UActorComponent*> AllComps;
		Actor->GetComponents(AllComps);
		for (UActorComponent* Comp : AllComps)
		{
			if (Comp->GetName().Equals(FCompName, ESearchCase::IgnoreCase)
				|| Comp->GetReadableName().Equals(FCompName, ESearchCase::IgnoreCase)
				|| Comp->GetClass()->GetName().Equals(FCompName, ESearchCase::IgnoreCase))
			{
				FoundComp = Comp;
				break;
			}
		}
		if (!FoundComp) { Session.Log(FString::Printf(TEXT("[FAIL] get_component_properties -> component \"%s\" not found on \"%s\""), *FCompName, *ActorId)); return sol::lua_nil; }

		// Parse options
		FString FFilter;
		bool bAll = false;
		bool bChangedOnly = false;

		if (Opts.has_value())
		{
			if (Opts.value().is<std::string>())
			{
				FFilter = NeoLuaStr::ToFString(Opts.value().as<std::string>());
			}
			else if (Opts.value().is<sol::table>())
			{
				sol::table T = Opts.value().as<sol::table>();
				if (auto V = T.get<sol::optional<std::string>>("filter")) FFilter = NeoLuaStr::ToFStringOpt(V);
				bAll = T.get_or("all", false);
				bChangedOnly = T.get_or("changed_only", true);
			}
			else if (Opts.value().is<bool>())
			{
				bAll = Opts.value().as<bool>();
			}
		}

		// Get CDO for comparison
		UObject* CDO = bChangedOnly ? FoundComp->GetClass()->GetDefaultObject() : nullptr;

		sol::table Result = LuaView.create_table();
		int32 Index = 1;

		for (TFieldIterator<FProperty> PropIt(FoundComp->GetClass()); PropIt; ++PropIt)
		{
			FProperty* Property = *PropIt;
			if (Property->HasAnyPropertyFlags(CPF_Deprecated)) continue;
			if (!bAll && !Property->HasAnyPropertyFlags(CPF_Edit)) continue;
			if (bAll && Property->HasAnyPropertyFlags(CPF_Transient)) continue;

			FString PropName = Property->GetName();
			if (!FFilter.IsEmpty() && !PropName.Contains(FFilter, ESearchCase::IgnoreCase)) continue;

			// Compare against CDO — skip if identical
			if (CDO)
			{
				if (Property->Identical_InContainer(FoundComp, CDO))
					continue;
			}

			FString Type = NeoStackToolUtils::GetPropertyTypeName(Property);
			FString Value = NeoStackToolUtils::GetPropertyValueAsString(FoundComp, Property, FoundComp);
			FString Category = Property->GetMetaData(TEXT("Category"));
			if (Category.IsEmpty()) Category = TEXT("Default");

			if (Value.Len() > 200) Value = Value.Left(197) + TEXT("...");

			sol::table Entry = LuaView.create_table();
			Entry["name"] = TCHAR_TO_UTF8(*PropName);
			Entry["type"] = TCHAR_TO_UTF8(*Type);
			Entry["value"] = TCHAR_TO_UTF8(*Value);
			Entry["category"] = TCHAR_TO_UTF8(*Category);
			Result[Index++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] get_component_properties(\"%s\", \"%s\"%s) -> %d properties"),
			*ActorId, *FCompName, bChangedOnly ? TEXT(", changed_only") : TEXT(""), Index - 1));
		return Result;
	});

	// list_actor_components(actor_name) -> array of {name, class}
	Lua.set_function("list_actor_components", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] list_actor_components -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(Name);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] list_actor_components(\"%s\") -> not found"), *ActorId)); return sol::lua_nil; }

		TArray<UActorComponent*> AllComps;
		Actor->GetComponents(AllComps);

		sol::table Result = LuaView.create_table();
		int32 Index = 1;
		for (UActorComponent* Comp : AllComps)
		{
			if (!Comp) continue;
			sol::table Entry = LuaView.create_table();
			Entry["name"] = TCHAR_TO_UTF8(*Comp->GetName());
			Entry["class"] = TCHAR_TO_UTF8(*Comp->GetClass()->GetName());
			Result[Index++] = Entry;
		}

		Session.Log(FString::Printf(TEXT("[OK] list_actor_components(\"%s\") -> %d components"), *ActorId, Index - 1));
		return Result;
	});
}

// ============================================================================
// Actor Duplication & Selection
// ============================================================================

static void BindSelectionAndDuplication(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// duplicate_actor(name, opts?) -> actor info table or nil
	Lua.set_function("duplicate_actor", [&Session](const std::string& Name, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] duplicate_actor -> no editor world")); return sol::lua_nil; }

		AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(Name));
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] duplicate_actor -> actor \"%s\" not found"), UTF8_TO_TCHAR(Name.c_str()))); return sol::lua_nil; }

		UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
		if (!ActorSub) { Session.Log(TEXT("[FAIL] duplicate_actor -> subsystem not available")); return sol::lua_nil; }

		// Parse offset
		FVector Offset = FVector::ZeroVector;
		if (Opts.has_value())
		{
			sol::optional<sol::table> OffsetTbl = (*Opts)["offset"];
			if (OffsetTbl.has_value())
				Offset = TableToVector(*OffsetTbl);
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Duplicate Actor")));
		AActor* NewActor = ActorSub->DuplicateActor(Actor, W, Offset);
		if (!NewActor)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] duplicate_actor(\"%s\") -> duplication failed"), UTF8_TO_TCHAR(Name.c_str())));
			return sol::lua_nil;
		}

		// Optionally set new label
		if (Opts.has_value())
		{
			sol::optional<std::string> NewLabel = (*Opts).get<sol::optional<std::string>>("new_label");
			if (NewLabel.has_value())
			{
				NewActor->SetActorLabel(NeoLuaStr::ToFStringOpt(NewLabel));
			}
		}

		Session.Log(FString::Printf(TEXT("[OK] duplicate_actor(\"%s\") -> \"%s\""), UTF8_TO_TCHAR(Name.c_str()), *NewActor->GetActorLabel()));
		return ActorToTable(LuaView, NewActor);
	});

	// select_actor(name) -> true or nil
	Lua.set_function("select_actor", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		if (!GEditor) { Session.Log(TEXT("[FAIL] select_actor -> no editor")); return sol::lua_nil; }
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] select_actor -> no editor world")); return sol::lua_nil; }

		AActor* Actor = FindActorByNameOrLabel(W, NeoLuaStr::ToFString(Name));
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] select_actor -> actor \"%s\" not found"), UTF8_TO_TCHAR(Name.c_str()))); return sol::lua_nil; }

		GEditor->SelectActor(Actor, /*bInSelected=*/true, /*bNotify=*/true);

		Session.Log(FString::Printf(TEXT("[OK] select_actor(\"%s\")"), UTF8_TO_TCHAR(Name.c_str())));
		return sol::make_object(LuaView, true);
	});

	// deselect_all() -> true
	Lua.set_function("deselect_all", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		if (!GEditor) { Session.Log(TEXT("[FAIL] deselect_all -> no editor")); return sol::lua_nil; }
		GEditor->SelectNone(/*bNoteSelectionChange=*/true, /*bDeselectBSPSurfs=*/true);

		Session.Log(TEXT("[OK] deselect_all()"));
		return sol::make_object(LuaView, true);
	});

	// get_selected_actors() -> array of actor info tables
	Lua.set_function("get_selected_actors", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		if (!GEditor) { Session.Log(TEXT("[FAIL] get_selected_actors -> no editor")); return sol::lua_nil; }
		USelection* Selection = GEditor->GetSelectedActors();
		if (!Selection) { Session.Log(TEXT("[FAIL] get_selected_actors -> no selection object")); return sol::lua_nil; }

		TArray<AActor*> SelectedActors;
		Selection->GetSelectedObjects<AActor>(SelectedActors);

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < SelectedActors.Num(); i++)
		{
			if (SelectedActors[i])
				Result[i + 1] = ActorToTable(LuaView, SelectedActors[i]);
		}

		Session.Log(FString::Printf(TEXT("[OK] get_selected_actors -> %d actors"), SelectedActors.Num()));
		return Result;
	});
}

// ============================================================================
// Streaming Level Management
// ============================================================================

namespace LuaBinding_LevelDesignPrivate
{

/** Find a streaming level by short name (e.g. "SubLevel_01") or full package name. */
ULevelStreaming* FindStreamingLevelByName(UWorld* World, const FString& Name)
{
	if (!World) return nullptr;

	for (ULevelStreaming* SL : World->GetStreamingLevels())
	{
		if (!SL) continue;

		// Match against full package name
		FString PkgName = SL->GetWorldAssetPackageFName().ToString();
		if (PkgName.Equals(Name, ESearchCase::IgnoreCase))
			return SL;

		// Match against short name (last part after /)
		FString ShortName;
		PkgName.Split(TEXT("/"), nullptr, &ShortName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		if (ShortName.Equals(Name, ESearchCase::IgnoreCase))
			return SL;
	}
	return nullptr;
}

/** Convert streaming level state enum to string. */
const TCHAR* StreamingStateToString(ELevelStreamingState State)
{
	switch (State)
	{
	case ELevelStreamingState::Removed:          return TEXT("Removed");
	case ELevelStreamingState::Unloaded:         return TEXT("Unloaded");
	case ELevelStreamingState::FailedToLoad:     return TEXT("FailedToLoad");
	case ELevelStreamingState::Loading:          return TEXT("Loading");
	case ELevelStreamingState::LoadedNotVisible:  return TEXT("LoadedNotVisible");
	case ELevelStreamingState::MakingVisible:    return TEXT("MakingVisible");
	case ELevelStreamingState::LoadedVisible:    return TEXT("LoadedVisible");
	case ELevelStreamingState::MakingInvisible:  return TEXT("MakingInvisible");
	default:                                     return TEXT("Unknown");
	}
}

/** Build a Lua table describing a streaming level. */
sol::table StreamingLevelToTable(sol::state_view& LuaView, ULevelStreaming* SL)
{
	sol::table T = LuaView.create_table();

	FString PkgName = SL->GetWorldAssetPackageFName().ToString();
	FString ShortName;
	PkgName.Split(TEXT("/"), nullptr, &ShortName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);

	T["name"] = std::string(TCHAR_TO_UTF8(*ShortName));
	T["package_name"] = std::string(TCHAR_TO_UTF8(*PkgName));
	T["is_loaded"] = SL->IsLevelLoaded();
	T["is_visible"] = SL->IsLevelVisible();
	T["streaming_state"] = std::string(TCHAR_TO_UTF8(StreamingStateToString(SL->GetLevelStreamingState())));

	// Level color
	FLinearColor C = SL->LevelColor;
	sol::table ColorT = LuaView.create_table();
	ColorT["r"] = C.R;
	ColorT["g"] = C.G;
	ColorT["b"] = C.B;
	ColorT["a"] = C.A;
	T["level_color"] = ColorT;

	// Transform
	FTransform Xf = SL->LevelTransform;
	sol::table XfT = LuaView.create_table();
	FVector Loc = Xf.GetLocation();
	FRotator Rot = Xf.Rotator();
	FVector Scale = Xf.GetScale3D();
	sol::table LocT = LuaView.create_table();
	LocT["x"] = Loc.X; LocT["y"] = Loc.Y; LocT["z"] = Loc.Z;
	sol::table RotT = LuaView.create_table();
	RotT["pitch"] = Rot.Pitch; RotT["yaw"] = Rot.Yaw; RotT["roll"] = Rot.Roll;
	sol::table ScT = LuaView.create_table();
	ScT["x"] = Scale.X; ScT["y"] = Scale.Y; ScT["z"] = Scale.Z;
	XfT["location"] = LocT;
	XfT["rotation"] = RotT;
	XfT["scale"] = ScT;
	T["transform"] = XfT;

	return T;
}

} // namespace LuaBinding_LevelDesignPrivate

static void BindStreamingLevels(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// list_streaming_levels() -> array of streaming level info tables
	Lua.set_function("list_streaming_levels", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] list_streaming_levels -> no editor world")); return sol::lua_nil; }

		const TArray<ULevelStreaming*>& Levels = W->GetStreamingLevels();

		sol::table Result = LuaView.create_table();
		int32 Idx = 1;
		for (ULevelStreaming* SL : Levels)
		{
			if (!SL) continue;
			Result[Idx++] = StreamingLevelToTable(LuaView, SL);
		}

		Session.Log(FString::Printf(TEXT("[OK] list_streaming_levels -> %d levels"), Idx - 1));
		return Result;
	});

	// set_streaming_level(name, opts) -> true or nil
	Lua.set_function("set_streaming_level", [&Session](const std::string& Name, sol::table Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] set_streaming_level -> no editor world")); return sol::lua_nil; }

		FString LevelName = NeoLuaStr::ToFString(Name);
		ULevelStreaming* SL = FindStreamingLevelByName(W, LevelName);
		if (!SL)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_streaming_level -> streaming level \"%s\" not found"), *LevelName));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Set Streaming Level")));

		sol::optional<bool> Loaded = Opts.get<sol::optional<bool>>("loaded");
		sol::optional<bool> Visible = Opts.get<sol::optional<bool>>("visible");

		TArray<FString> Changes;

		if (Loaded.has_value())
		{
			SL->SetShouldBeLoaded(*Loaded);
			Changes.Add(FString::Printf(TEXT("loaded=%s"), *Loaded ? TEXT("true") : TEXT("false")));
		}

		if (Visible.has_value())
		{
			SL->SetShouldBeVisible(*Visible);
			Changes.Add(FString::Printf(TEXT("visible=%s"), *Visible ? TEXT("true") : TEXT("false")));
		}

		// Transform support: location, rotation, scale
		if (auto LT = Opts.get<sol::optional<sol::table>>("location"))
		{
			FTransform Xf = SL->LevelTransform;
			Xf.SetLocation(TableToVector(LT.value()));
			SL->LevelTransform = Xf;
			Changes.Add(TEXT("location"));
		}
		if (auto RT = Opts.get<sol::optional<sol::table>>("rotation"))
		{
			FTransform Xf = SL->LevelTransform;
			Xf.SetRotation(FQuat(TableToRotator(RT.value())));
			SL->LevelTransform = Xf;
			Changes.Add(TEXT("rotation"));
		}

#if WITH_EDITOR
		// Also sync editor visibility so the level shows/hides in the viewport immediately
		if (Visible.has_value())
		{
			SL->SetShouldBeVisibleInEditor(*Visible);
		}
		else if (Loaded.has_value() && !(*Loaded))
		{
			// If unloading, also hide in editor
			SL->SetShouldBeVisibleInEditor(false);
		}
#endif

		Session.Log(FString::Printf(TEXT("[OK] set_streaming_level(\"%s\") -> %s"),
			*LevelName, *FString::Join(Changes, TEXT(", "))));
		return sol::make_object(LuaView, true);
	});

	// add_streaming_level(package_path) -> streaming level info table or nil
	Lua.set_function("add_streaming_level", [&Session](const std::string& PackagePath, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] add_streaming_level -> no editor world")); return sol::lua_nil; }

		FString PkgPath = NeoLuaStr::ToFString(PackagePath);

		// Check if already exists
		ULevelStreaming* Existing = FindStreamingLevelByName(W, PkgPath);
		if (Existing)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add_streaming_level -> \"%s\" already exists as a streaming level"), *PkgPath));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Add Streaming Level")));

		ULevelStreaming* NewSL = UEditorLevelUtils::AddLevelToWorld(W, *PkgPath, ULevelStreamingDynamic::StaticClass());
		if (!NewSL)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add_streaming_level(\"%s\") -> failed to add level"), *PkgPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] add_streaming_level(\"%s\")"), *PkgPath));
		return StreamingLevelToTable(LuaView, NewSL);
	});

	// remove_streaming_level(name) -> true or nil
	Lua.set_function("remove_streaming_level", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] remove_streaming_level -> no editor world")); return sol::lua_nil; }

		FString LevelName = NeoLuaStr::ToFString(Name);
		ULevelStreaming* SL = FindStreamingLevelByName(W, LevelName);
		if (!SL)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] remove_streaming_level -> streaming level \"%s\" not found"), *LevelName));
			return sol::lua_nil;
		}

		ULevel* LoadedLevel = SL->GetLoadedLevel();

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Remove Streaming Level")));

		if (LoadedLevel)
		{
			// Use editor utility to properly remove the level
			bool bRemoved = UEditorLevelUtils::RemoveLevelFromWorld(LoadedLevel);
			if (!bRemoved)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove_streaming_level(\"%s\") -> RemoveLevelFromWorld failed"), *LevelName));
				return sol::lua_nil;
			}
		}
		else
		{
			// Level not loaded — just remove the streaming object from the world
			W->RemoveStreamingLevel(SL);
			SL->MarkAsGarbage();
		}

		Session.Log(FString::Printf(TEXT("[OK] remove_streaming_level(\"%s\")"), *LevelName));
		return sol::make_object(LuaView, true);
	});
}

static void BindLevelManagement(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// create_level(path, opts?) -> table or nil
	Lua.set_function("create_level", [&Session](const std::string& Path, sol::optional<sol::table> MaybeOpts, sol::this_state S) -> sol::object
	{
		FString AssetPath = NeoLuaStr::ToFString(Path);
		FText PathReason;
		if (!FPackageName::IsValidLongPackageName(AssetPath, false, &PathReason))
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] create_level(\"%s\") -> invalid writable content path: %s"),
				*AssetPath,
				*PathReason.ToString()));
			return sol::lua_nil;
		}
		if (FPackageName::DoesPackageExist(AssetPath))
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] create_level(\"%s\") -> package already exists; refusing to replace an existing map"),
				*AssetPath));
			return sol::lua_nil;
		}

		bool bWorldPartition = false;
		bool bOpen = true;
		FString TemplatePath;

		if (MaybeOpts.has_value())
		{
			sol::table Opts = *MaybeOpts;
			bWorldPartition = Opts.get_or("world_partition", false);
			bOpen = Opts.get_or("open", true);
			TemplatePath = NeoLuaStr::ToFString(Opts.get_or<std::string>("template", ""));
		}

		// Resolve template aliases — agents can use short names. Treat the
		// explicit blank aliases as NewBlankMap rather than passing an invalid
		// pseudo-path into NewMapFromTemplate. UE's NewMapFromTemplate returns
		// the current editor world even when its internal LoadMap fails, so a
		// missing template must be rejected before any world mutation.
		if (!TemplatePath.IsEmpty())
		{
			if (TemplatePath.Equals(TEXT("empty"), ESearchCase::IgnoreCase)
				|| TemplatePath.Equals(TEXT("blank"), ESearchCase::IgnoreCase))
				TemplatePath.Reset();
			else if (TemplatePath.Equals(TEXT("open_world"), ESearchCase::IgnoreCase) || TemplatePath.Equals(TEXT("OpenWorld"), ESearchCase::IgnoreCase))
				TemplatePath = TEXT("/Engine/Maps/Templates/OpenWorld");
			else if (TemplatePath.Equals(TEXT("basic"), ESearchCase::IgnoreCase) || TemplatePath.Equals(TEXT("default"), ESearchCase::IgnoreCase))
				TemplatePath = TEXT("/Engine/Maps/Templates/Template_Default");
		}

		if (!TemplatePath.IsEmpty()
			&& (!FPackageName::IsValidLongPackageName(TemplatePath)
				|| !FPackageName::DoesPackageExist(TemplatePath)))
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] create_level(\"%s\") -> template map \"%s\" does not exist; use \"empty\", \"blank\", \"basic\", \"open_world\", or a valid map package path"),
				*AssetPath,
				*TemplatePath));
			return sol::lua_nil;
		}

		// Map replacement resets transactions, destroys the current world, and
		// installs tick functions for the replacement. Treat creation as a
		// committed editor-lifecycle boundary: wait for a stable editor, create and
		// save from the core ticker after Engine Tick, then keep Lua suspended until
		// the replacement world has completed three ordinary editor ticks.
		lua_State* L = S.lua_state();
		const TWeakPtr<FNeoLuaState> WeakRunner = FNeoLuaState::FindForState(L);
		UE::NeoStack::Lua::AwaitAsync(
			L,
			[AssetPath, TemplatePath, bWorldPartition, bOpen, WeakRunner](
				UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
				const TSharedRef<FDeferredLevelCreateResult> Result =
					MakeShared<FDeferredLevelCreateResult>();
				const TSharedRef<int32> PreCreateStableTicks = MakeShared<int32>(0);
				const TSharedRef<int32> PostCreateStableTicks = MakeShared<int32>(0);
				const TSharedRef<int32> RemainingTicks = MakeShared<int32>(240);
				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda(
						[AssetPath, TemplatePath, bWorldPartition, bOpen, WeakRunner,
						 SharedContinuation, Result, PreCreateStableTicks,
						 PostCreateStableTicks, RemainingTicks](float) -> bool
						{
							--*RemainingTicks;
							if (!Result->bAttempted)
							{
								const bool bSettled = IsEditorMapLifecycleSettled();
								*PreCreateStableTicks = bSettled
									? *PreCreateStableTicks + 1
									: 0;
								if (*PreCreateStableTicks < 3 && *RemainingTicks > 0)
								{
									return true;
								}
								if (*PreCreateStableTicks < 3)
								{
									if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
									{
										if (FLuaSessionData* LiveSession = Runner->GetSession())
										{
											LiveSession->Log(FString::Printf(
								TEXT("[FAIL] create_level(\"%s\") -> editor lifecycle did not settle within 240 ticks"),
												*AssetPath));
										}
									}
									(*SharedContinuation)([](lua_State* CoroL) -> int
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									});
									return false;
								}
								CreateLevelAtLifecycleBoundary(
									AssetPath,
									TemplatePath,
									bWorldPartition,
									bOpen,
									*Result);
								if (!Result->bSuccess)
								{
									if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
									{
										if (FLuaSessionData* LiveSession = Runner->GetSession())
										{
											LiveSession->Log(Result->LogMessage);
										}
									}
									(*SharedContinuation)([](lua_State* CoroL) -> int
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									});
									return false;
								}
								return true;
							}
							UWorld* CurrentWorld = GetEditorWorld();
							const bool bSettled =
								IsEditorMapLifecycleSettled()
								&& Result->StableWorld.IsValid()
								&& CurrentWorld == Result->StableWorld.Get()
								&& IsValid(CurrentWorld)
								&& !CurrentWorld->bIsTearingDown
								&& CurrentWorld->WorldType == EWorldType::Editor
								&& CurrentWorld->PersistentLevel;
							*PostCreateStableTicks = bSettled
								? *PostCreateStableTicks + 1
								: 0;
							if (*PostCreateStableTicks < 3 && *RemainingTicks > 0)
							{
								return true;
							}
							if (*PostCreateStableTicks >= 3
								&& Result->bRestoreRequired
								&& !Result->bRestoreAttempted)
							{
								Result->bRestoreAttempted = true;
								UWorld* RestoredWorld =
									UEditorLoadingAndSavingUtils::LoadMap(Result->PreviousMap);
								Result->bRestored =
									IsValid(RestoredWorld)
									&& RestoredWorld->GetOutermost()
									&& RestoredWorld->GetOutermost()->GetName() == Result->PreviousMap;
								if (!Result->bRestored)
								{
									if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
									{
										if (FLuaSessionData* LiveSession = Runner->GetSession())
										{
											LiveSession->Log(FString::Printf(
												TEXT("[FAIL] create_level(\"%s\") -> created map but failed to restore previous map \"%s\""),
												*Result->AssetPath,
												*Result->PreviousMap));
										}
									}
									(*SharedContinuation)([](lua_State* CoroL) -> int
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									});
									return false;
								}
								Result->StableWorld = RestoredWorld;
								*PostCreateStableTicks = 0;
								return true;
							}
							const bool bReady = *PostCreateStableTicks >= 3;
							if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
							{
								if (FLuaSessionData* LiveSession = Runner->GetSession())
								{
									LiveSession->Log(bReady
										? FString::Printf(
											TEXT("[OK] create_level(\"%s\", world_partition=%s, open=%s) -> lifecycle checkpoint committed"),
											*Result->AssetPath,
											Result->bWorldPartition ? TEXT("true") : TEXT("false"),
											Result->bRestored ? TEXT("false") : TEXT("true"))
										: FString::Printf(
							TEXT("[FAIL] create_level(\"%s\") -> replacement world did not settle within 240 ticks"),
											*AssetPath));
								}
							}
							(*SharedContinuation)(
								[Result, bReady](lua_State* CoroL) -> int
								{
									if (!bReady)
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									}
									sol::state_view ResumeLua(CoroL);
									sol::table Table = ResumeLua.create_table();
									Table["path"] = TCHAR_TO_UTF8(*Result->AssetPath);
									Table["created_package"] = TCHAR_TO_UTF8(*Result->CreatedPackageName);
									Table["created_world_name"] = TCHAR_TO_UTF8(*Result->CreatedWorldName);
									Table["template"] = Result->TemplatePath.IsEmpty()
										? "blank"
										: TCHAR_TO_UTF8(*Result->TemplatePath);
									Table["world_partition"] = Result->bWorldPartition;
									Table["open"] = !Result->bRestored;
									Table["lifecycle_stable_ticks"] = 3;
									return sol::stack::push(CoroL, Table);
								});
							return false;
						}),
					0.0f);
			});
		return sol::lua_nil; // AwaitAsync long-jumps through lua_yield.
	});

	// load_level(path) -> true or nil
	Lua.set_function("load_level", [&Session](const std::string& Path, sol::this_state S) -> sol::object
	{
		const FString LevelPath = NeoLuaStr::ToFString(Path);
		if (LevelPath.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] load_level -> path is empty"));
			return sol::lua_nil;
		}

		// LoadMap resets the editor transaction buffer and destroys the current editor
		// world, so it must never run inside NeoLua's outer edit transaction. Yield,
		// require three consecutive fully-settled editor ticks, and run LoadMap in the
		// core ticker after the editor/world tick and frame-end sync have completed.
		// LoadMap returns before the replacement world has completed a normal editor
		// tick, so the coroutine stays suspended until that world survives three
		// complete post-load ticks. A request for the already-current package is a safe
		// no-op: UE's native LoadMap has no same-map guard.
		lua_State* L = S.lua_state();
		const TWeakPtr<FNeoLuaState> WeakRunner = FNeoLuaState::FindForState(L);
		const std::string OriginalPath = Path;
		UE::NeoStack::Lua::AwaitAsync(
			L,
			[OriginalPath, WeakRunner](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
				const TSharedRef<int32> PreLoadStableTicks = MakeShared<int32>(0);
				const TSharedRef<int32> PostLoadStableTicks = MakeShared<int32>(0);
				const TSharedRef<int32> RemainingTicks = MakeShared<int32>(180);
				const TSharedRef<bool> bLoadAttempted = MakeShared<bool>(false);
				const TSharedRef<bool> bLoadSucceeded = MakeShared<bool>(false);
				const TSharedRef<TWeakObjectPtr<UWorld>> LoadedWorld =
					MakeShared<TWeakObjectPtr<UWorld>>();
				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda(
						[OriginalPath, WeakRunner, SharedContinuation, PreLoadStableTicks,
						 PostLoadStableTicks, RemainingTicks, bLoadAttempted,
						 bLoadSucceeded, LoadedWorld](float) -> bool
						{
							auto IsEditorLifecycleSettled = []() -> bool
							{
								bool bSettled =
								GUnrealEd
								&& !GUnrealEd->IsPlaySessionRequestQueued()
								&& !GUnrealEd->IsPlayingSessionInEditor()
								&& GEditor
								&& GEditor->PlayWorld == nullptr;
								if (bSettled && GEngine)
								{
									for (const FWorldContext& Context : GEngine->GetWorldContexts())
									{
										if (Context.WorldType == EWorldType::PIE
											|| Context.WorldType == EWorldType::GamePreview)
										{
											bSettled = false;
											break;
										}
									}
								}
								return bSettled;
							};

							--*RemainingTicks;
							if (!*bLoadAttempted)
							{
								const bool bPreLoadSettled = IsEditorLifecycleSettled();
								*PreLoadStableTicks = bPreLoadSettled ? *PreLoadStableTicks + 1 : 0;
								if (*PreLoadStableTicks < 3 && *RemainingTicks > 0)
								{
									return true;
								}

								if (*PreLoadStableTicks < 3)
								{
									if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
									{
										if (FLuaSessionData* LiveSession = Runner->GetSession())
										{
											LiveSession->Log(TEXT(
												"[FAIL] load_level -> editor lifecycle did not settle before map load within 180 ticks"));
										}
									}
									(*SharedContinuation)(
										[](lua_State* CoroL) -> int
										{
											return sol::stack::push(CoroL, sol::lua_nil);
										});
									return false;
								}

								if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
								{
									if (FLuaSessionData* LiveSession = Runner->GetSession())
									{
										const FString LevelPath = NeoLuaStr::ToFString(OriginalPath);
										FString LocalPath;
										FString RequestedPackage;
										FString Extension;
										const bool bResolvedPackage = FPackageName::TryConvertToMountedPath(
											LevelPath,
											&LocalPath,
											&RequestedPackage,
											nullptr,
											nullptr,
											&Extension,
											nullptr);
										UWorld* CurrentWorld = GEditor
											? GEditor->GetEditorWorldContext().World()
											: nullptr;
										const FString CurrentPackage =
											CurrentWorld && CurrentWorld->GetOutermost()
												? CurrentWorld->GetOutermost()->GetName()
												: FString();

										if (bResolvedPackage
											&& IsValid(CurrentWorld)
											&& !CurrentWorld->bIsTearingDown
											&& CurrentPackage == RequestedPackage)
										{
											LiveSession->Log(FString::Printf(
												TEXT("[OK] load_level(\"%s\") -> already current; skipped destructive reload"),
												*LevelPath));
											(*SharedContinuation)(
												[](lua_State* CoroL) -> int
												{
													return sol::stack::push(CoroL, true);
												});
											return false;
										}

										// UEditorLoadingAndSavingUtils::LoadMap accepts either a content
										// path or filename. CoreTicker runs after Engine Tick completes.
										UWorld* Loaded = UEditorLoadingAndSavingUtils::LoadMap(LevelPath);
										*bLoadAttempted = true;
										*LoadedWorld = Loaded ? Loaded : (GEditor
											? GEditor->GetEditorWorldContext().World()
											: nullptr);
										*bLoadSucceeded =
											IsValid(Loaded)
											&& Loaded->GetOutermost()
											&& (!bResolvedPackage
												|| Loaded->GetOutermost()->GetName() == RequestedPackage);
										if (!*bLoadSucceeded)
										{
											LiveSession->Log(FString::Printf(
												TEXT("[FAIL] load_level(\"%s\") -> failed to load the requested map; waiting for editor-world recovery"),
												*LevelPath));
										}
									}
								}
								if (!*bLoadAttempted)
								{
									(*SharedContinuation)(
										[](lua_State* CoroL) -> int
										{
											return sol::stack::push(CoroL, sol::lua_nil);
										});
									return false;
								}
								return true;
							}

							UWorld* CurrentWorld = GEditor
								? GEditor->GetEditorWorldContext().World()
								: nullptr;
							const bool bPostLoadSettled =
								IsEditorLifecycleSettled()
								&& LoadedWorld->IsValid()
								&& CurrentWorld == LoadedWorld->Get()
								&& IsValid(CurrentWorld)
								&& !CurrentWorld->bIsTearingDown
								&& CurrentWorld->WorldType == EWorldType::Editor
								&& CurrentWorld->PersistentLevel;
							*PostLoadStableTicks = bPostLoadSettled ? *PostLoadStableTicks + 1 : 0;
							if (*PostLoadStableTicks < 3 && *RemainingTicks > 0)
							{
								return true;
							}

							const bool bReady = *PostLoadStableTicks >= 3;
							const bool bResult = bReady && *bLoadSucceeded;
							if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
							{
								if (FLuaSessionData* LiveSession = Runner->GetSession())
								{
									const FString LevelPath = NeoLuaStr::ToFString(OriginalPath);
									if (bResult)
									{
										LiveSession->Log(FString::Printf(
											TEXT("[OK] load_level(\"%s\") -> replacement world stable for %d ticks"),
											*LevelPath,
											*PostLoadStableTicks));
									}
									else if (!bReady)
									{
										LiveSession->Log(FString::Printf(
											TEXT("[FAIL] load_level(\"%s\") -> replacement editor world did not settle within 180 ticks"),
											*LevelPath));
									}
								}
							}
							(*SharedContinuation)(
								[bResult](lua_State* CoroL) -> int
								{
									if (!bResult)
									{
										return sol::stack::push(CoroL, sol::lua_nil);
									}
									return sol::stack::push(CoroL, true);
								});
							return false;
						}),
					0.0f);
			});
		return sol::lua_nil; // AwaitAsync long-jumps through lua_yield.
	});

	// save_level_as(path) -> true or nil
	Lua.set_function("save_level_as", [&Session](const std::string& Path, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		FString AssetPath = NeoLuaStr::ToFString(Path);

		if (AssetPath.IsEmpty())
		{
			Session.Log(TEXT("[FAIL] save_level_as -> path is empty"));
			return sol::lua_nil;
		}

		UWorld* W = GetEditorWorld();
		if (!W)
		{
			Session.Log(TEXT("[FAIL] save_level_as -> no editor world"));
			return sol::lua_nil;
		}

		bool bSaved = UEditorLoadingAndSavingUtils::SaveMap(W, AssetPath);
		if (!bSaved)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] save_level_as(\"%s\") -> save failed"), *AssetPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] save_level_as(\"%s\")"), *AssetPath));
		return sol::make_object(LuaView, true);
	});
}

// ============================================================================
// Component Management (standalone functions)
// ============================================================================

namespace LuaBinding_LevelDesignPrivate
{
static UActorComponent* FindComponentByName(AActor* Actor, const FString& CompName)
{
	TArray<UActorComponent*> AllComps;
	Actor->GetComponents(AllComps);
	for (UActorComponent* Comp : AllComps)
	{
		if (Comp->GetName().Equals(CompName, ESearchCase::IgnoreCase)
			|| Comp->GetReadableName().Equals(CompName, ESearchCase::IgnoreCase))
		{
			return Comp;
		}
	}
	return nullptr;
}
} // namespace LuaBinding_LevelDesignPrivate

static UClass* FindComponentClass(const FString& ClassName)
{
	// Try the supplied class reference first. This supports optional plugin
	// components passed as /Script/PluginName.ComponentClass.
	if (UClass* DirectClass = NeoLuaAsset::Resolve<UClass>(ClassName))
	{
		if (DirectClass->IsChildOf(UActorComponent::StaticClass())
			&& !DirectClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return DirectClass;
		}
	}
	if (UClass* DirectClass = FindObject<UClass>(nullptr, *ClassName))
	{
		if (DirectClass->IsChildOf(UActorComponent::StaticClass())
			&& !DirectClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return DirectClass;
		}
	}

	// Try exact UClass lookup in Engine for short names
	FString FullPath = FString::Printf(TEXT("/Script/Engine.%s"), *ClassName);
	UClass* FoundClass = FindObject<UClass>(nullptr, *FullPath);
	if (FoundClass && FoundClass->IsChildOf(UActorComponent::StaticClass()))
		return FoundClass;

	// Try common module paths
	static const TCHAR* ModulePaths[] = {
		TEXT("/Script/Engine."),
		TEXT("/Script/Paper2D."),
		TEXT("/Script/Niagara."),
		TEXT("/Script/UMG."),
		TEXT("/Script/NavigationSystem."),
	};
	for (const TCHAR* Prefix : ModulePaths)
	{
		FString Path = FString(Prefix) + ClassName;
		FoundClass = FindObject<UClass>(nullptr, *Path);
		if (FoundClass && FoundClass->IsChildOf(UActorComponent::StaticClass()))
			return FoundClass;
	}

	// Fall back to iterating all classes
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->GetName().Equals(ClassName, ESearchCase::IgnoreCase)
			&& It->IsChildOf(UActorComponent::StaticClass())
			&& !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return *It;
		}
	}
	return nullptr;
}

static void BindComponentManagement(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// add_component(actor_name, params) -> table or nil
	Lua.set_function("add_component", [&Session](const std::string& ActorName, sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] add_component -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] add_component(\"%s\") -> actor not found"), *ActorId)); return sol::lua_nil; }

		// Required: type
		auto TypeOpt = Params.get<sol::optional<std::string>>("type");
		if (!TypeOpt.has_value()) { Session.Log(TEXT("[FAIL] add_component -> 'type' required (component class name)")); return sol::lua_nil; }
		FString TypeName = NeoLuaStr::ToFStringOpt(TypeOpt);

		UClass* CompClass = FindComponentClass(TypeName);
		if (!CompClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add_component -> component class '%s' not found"), *TypeName));
			return sol::lua_nil;
		}

		// Optional: name
		FString CompName = TypeName;
		if (auto V = Params.get<sol::optional<std::string>>("name"))
			CompName = NeoLuaStr::ToFStringOpt(V);

		const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDAddComponent", "Level Design: Add Component"));
		Actor->Modify();

		UActorComponent* NewComp = NewObject<UActorComponent>(Actor, CompClass, FName(*CompName), RF_Transactional);
		if (!NewComp)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] add_component -> failed to create '%s'"), *TypeName));
			return sol::lua_nil;
		}

		// If it's a scene component, attach to root
		USceneComponent* SceneComp = Cast<USceneComponent>(NewComp);
		if (SceneComp)
		{
			USceneComponent* Root = Actor->GetRootComponent();
			if (Root)
			{
				SceneComp->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
			}
			else
			{
				// No root — make this the root
				Actor->SetRootComponent(SceneComp);
			}
		}

		NewComp->RegisterComponent();
		Actor->AddInstanceComponent(NewComp);

		// Optional post-creation setup: mesh
		if (auto V = Params.get<sol::optional<std::string>>("mesh"))
		{
			UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(NewComp);
			if (SMC)
			{
				UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFStringOpt(V));
				if (Mesh) SMC->SetStaticMesh(Mesh);
			}
		}

		// Optional: material
		if (auto V = Params.get<sol::optional<std::string>>("material"))
		{
			UMeshComponent* MC = Cast<UMeshComponent>(NewComp);
			if (MC)
			{
				UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
				if (Mat) MC->SetMaterial(0, Mat);
			}
		}

		Actor->RerunConstructionScripts();
		Actor->MarkPackageDirty();

		// Build result
		sol::table Result = LuaView.create_table();
		Result["name"] = std::string(TCHAR_TO_UTF8(*NewComp->GetName()));
		Result["class"] = std::string(TCHAR_TO_UTF8(*NewComp->GetClass()->GetName()));
		Result["is_scene_component"] = (SceneComp != nullptr);

		Session.Log(FString::Printf(TEXT("[OK] add_component(\"%s\", {type=\"%s\", name=\"%s\"})"),
			*ActorId, *TypeName, *NewComp->GetName()));
		return Result;
	});

	// remove_component(actor_name, component_name) -> true or nil
	Lua.set_function("remove_component", [&Session](const std::string& ActorName, const std::string& CompName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] remove_component -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] remove_component(\"%s\") -> actor not found"), *ActorId)); return sol::lua_nil; }

		FString ComponentName = NeoLuaStr::ToFString(CompName);
		UActorComponent* Comp = LuaBinding_LevelDesignPrivate::FindComponentByName(Actor, ComponentName);
		if (!Comp)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] remove_component(\"%s\", \"%s\") -> component not found"), *ActorId, *ComponentName));
			return sol::lua_nil;
		}

		const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDRemoveComponent", "Level Design: Remove Component"));
		Actor->Modify();
		Actor->RemoveInstanceComponent(Comp);
		Comp->DestroyComponent();
		Actor->RerunConstructionScripts();
		Actor->MarkPackageDirty();

		Session.Log(FString::Printf(TEXT("[OK] remove_component(\"%s\", \"%s\")"), *ActorId, *ComponentName));
		return sol::make_object(LuaView, true);
	});

	// configure_component(actor_name, component_name, params) -> table or nil
	Lua.set_function("configure_component", [&Session](const std::string& ActorName, const std::string& CompName, sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] configure_component -> no editor world")); return sol::lua_nil; }

		FString ActorId = NeoLuaStr::ToFString(ActorName);
		AActor* Actor = FindActorByNameOrLabel(W, ActorId);
		if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] configure_component(\"%s\") -> actor not found"), *ActorId)); return sol::lua_nil; }

		FString ComponentName = NeoLuaStr::ToFString(CompName);
		UActorComponent* Comp = LuaBinding_LevelDesignPrivate::FindComponentByName(Actor, ComponentName);
		if (!Comp)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] configure_component(\"%s\", \"%s\") -> component not found"), *ActorId, *ComponentName));
			return sol::lua_nil;
		}

		const FScopedTransaction Tx(NSLOCTEXT("AIK", "LDConfigComp", "Level Design: Configure Component"));
		Comp->Modify();
		TArray<FString> Changes;

		// Specific handlers for common component properties

		// mesh (StaticMeshComponent)
		if (auto V = Params.get<sol::optional<std::string>>("mesh"))
		{
			UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(Comp);
			if (SMC)
			{
				UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(NeoLuaStr::ToFStringOpt(V));
				if (Mesh) { SMC->SetStaticMesh(Mesh); Changes.Add(TEXT("mesh")); }
			}
		}

		// material
		if (auto V = Params.get<sol::optional<std::string>>("material"))
		{
			UMeshComponent* MC = Cast<UMeshComponent>(Comp);
			if (MC)
			{
				UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(V));
				if (Mat) { MC->SetMaterial(0, Mat); Changes.Add(TEXT("material")); }
			}
		}

		// material_index + material (set material at specific index)
		if (auto IdxOpt = Params.get<sol::optional<int>>("material_index"))
		{
			if (auto MatOpt = Params.get<sol::optional<std::string>>("material"))
			{
				UMeshComponent* MC = Cast<UMeshComponent>(Comp);
				if (MC)
				{
					UMaterialInterface* Mat = NeoLuaAsset::Resolve<UMaterialInterface>(NeoLuaStr::ToFStringOpt(MatOpt));
					if (Mat) { MC->SetMaterial(IdxOpt.value(), Mat); Changes.Add(TEXT("material_index")); }
				}
			}
		}

		// intensity (LightComponent)
		if (auto V = Params.get<sol::optional<double>>("intensity"))
		{
			ULightComponent* LC = Cast<ULightComponent>(Comp);
			if (LC) { LC->SetIntensity(static_cast<float>(V.value())); Changes.Add(TEXT("intensity")); }
		}

		// color (LightComponent, as "R,G,B" string)
		if (auto V = Params.get<sol::optional<std::string>>("color"))
		{
			ULightComponent* LC = Cast<ULightComponent>(Comp);
			if (LC)
			{
				FString ColorStr = NeoLuaStr::ToFStringOpt(V);
				TArray<FString> Parts;
				ColorStr.ParseIntoArray(Parts, TEXT(","), true);
				if (Parts.Num() >= 3)
				{
					FColor C(FCString::Atoi(*Parts[0]), FCString::Atoi(*Parts[1]), FCString::Atoi(*Parts[2]));
					LC->SetLightColor(C);
					Changes.Add(TEXT("color"));
				}
			}
		}

		// attenuation_radius (PointLight/SpotLight)
		if (auto V = Params.get<sol::optional<double>>("attenuation_radius"))
		{
			UPointLightComponent* PLC = Cast<UPointLightComponent>(Comp);
			if (PLC) { PLC->SetAttenuationRadius(static_cast<float>(V.value())); Changes.Add(TEXT("attenuation_radius")); }
		}

		// visibility
		if (auto V = Params.get<sol::optional<bool>>("visible"))
		{
			USceneComponent* SC = Cast<USceneComponent>(Comp);
			if (SC) { SC->SetVisibility(V.value(), /*bPropagateToChildren=*/ true); Changes.Add(TEXT("visible")); }
		}

		// relative location
		if (auto LT = Params.get<sol::optional<sol::table>>("location"))
		{
			USceneComponent* SC = Cast<USceneComponent>(Comp);
			if (SC) { SC->SetRelativeLocation(TableToVector(LT.value())); Changes.Add(TEXT("location")); }
		}

		// relative rotation
		if (auto RT = Params.get<sol::optional<sol::table>>("rotation"))
		{
			USceneComponent* SC = Cast<USceneComponent>(Comp);
			if (SC) { SC->SetRelativeRotation(TableToRotator(RT.value())); Changes.Add(TEXT("rotation")); }
		}

		// relative scale
		if (auto ST = Params.get<sol::optional<sol::table>>("scale"))
		{
			USceneComponent* SC = Cast<USceneComponent>(Comp);
			if (SC) { SC->SetRelativeScale3D(TableToVector(ST.value())); Changes.Add(TEXT("scale")); }
		}

		// Generic property bag — set arbitrary UPROPERTYs
		if (auto PropT = Params.get<sol::optional<sol::table>>("property"))
		{
			for (auto& KV : PropT.value())
			{
				if (!KV.first.is<std::string>() || !KV.second.is<std::string>()) continue;
				FString PropName = NeoLuaStr::ToFString(KV.first.as<std::string>());
				FString PropValue = NeoLuaStr::ToFString(KV.second.as<std::string>());

				FProperty* Prop = NeoLuaProperty::FindPropertyByName(Comp->GetClass(), PropName);
				if (Prop)
				{
					Comp->PreEditChange(Prop);
					FString Error;
					if (NeoLuaProperty::SetPropertyValueFromStringSafe(
						Prop,
						Prop->ContainerPtrToValuePtr<void>(Comp),
						Comp,
						PropValue,
						Error))
					{
						FPropertyChangedEvent PropEvent(Prop, EPropertyChangeType::ValueSet);
						Comp->PostEditChangeProperty(PropEvent);
						Changes.Add(PropName);
					}
					else
					{
						FPropertyChangedEvent FailEvent(Prop, EPropertyChangeType::Unspecified);
						Comp->PostEditChangeProperty(FailEvent);
						Session.Log(FString::Printf(TEXT("[WARN] configure_component -> failed to set '%s' on %s (%s)"), *PropName, *Comp->GetClass()->GetName(), *Error));
					}
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[WARN] configure_component -> property '%s' not found on %s"), *PropName, *Comp->GetClass()->GetName()));
				}
			}
		}

		Comp->MarkRenderStateDirty();
		Actor->MarkPackageDirty();

		if (Changes.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[WARN] configure_component(\"%s\", \"%s\") -> no properties changed"), *ActorId, *ComponentName));
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[OK] configure_component(\"%s\", \"%s\") -> %s"),
				*ActorId, *ComponentName, *FString::Join(Changes, TEXT(", "))));
		}

		sol::table Result = LuaView.create_table();
		Result["name"] = std::string(TCHAR_TO_UTF8(*Comp->GetName()));
		Result["class"] = std::string(TCHAR_TO_UTF8(*Comp->GetClass()->GetName()));
		return Result;
		});

		// tick_component(actor_name, component_name, opts?) -> table or nil
		Lua.set_function("tick_component", [&Session](const std::string& ActorName, const std::string& CompName,
			sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			UWorld* W = GetEditorWorld();
			if (!W) { Session.Log(TEXT("[FAIL] tick_component -> no editor world")); return sol::lua_nil; }

			FString ActorId = NeoLuaStr::ToFString(ActorName);
			AActor* Actor = FindActorByNameOrLabel(W, ActorId);
			if (!Actor) { Session.Log(FString::Printf(TEXT("[FAIL] tick_component(\"%s\") -> actor not found"), *ActorId)); return sol::lua_nil; }

			FString ComponentName = NeoLuaStr::ToFString(CompName);
			UActorComponent* Comp = LuaBinding_LevelDesignPrivate::FindComponentByName(Actor, ComponentName);
			if (!Comp)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] tick_component(\"%s\", \"%s\") -> component not found"), *ActorId, *ComponentName));
				return sol::lua_nil;
			}
			if (!Comp->IsRegistered())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] tick_component(\"%s\", \"%s\") -> component is not registered"), *ActorId, *ComponentName));
				return sol::lua_nil;
			}

			double DeltaSeconds = 1.0 / 60.0;
			int32 Count = 1;
			if (Opts.has_value())
			{
				sol::table T = Opts.value();
				DeltaSeconds = T.get_or("delta", DeltaSeconds);
				Count = T.get_or("count", Count);
			}
			if (!FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0.0 || Count <= 0 || Count > 600)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] tick_component(\"%s\", \"%s\") -> invalid delta/count"), *ActorId, *ComponentName));
				return sol::lua_nil;
			}

			for (int32 Index = 0; Index < Count; ++Index)
			{
				Comp->TickComponent(static_cast<float>(DeltaSeconds), LEVELTICK_All, &Comp->PrimaryComponentTick);
			}

			sol::table Result = LuaView.create_table();
			Result["name"] = std::string(TCHAR_TO_UTF8(*Comp->GetName()));
			Result["class"] = std::string(TCHAR_TO_UTF8(*Comp->GetClass()->GetName()));
			Result["delta"] = DeltaSeconds;
			Result["count"] = Count;
			Session.Log(FString::Printf(TEXT("[OK] tick_component(\"%s\", \"%s\") -> %d tick(s)"),
				*ActorId, *ComponentName, Count));
			return sol::make_object(LuaView, Result);
		});
	}

// ============================================================================
// Editor Workflow — grouping, level transfer, current-level, bulk ops
// ============================================================================

namespace LuaBinding_LevelDesignPrivate
{

// Resolve a Lua array of actor labels/names into a TArray<AActor*>. Silently skips
// unresolved entries; OutMissing receives the labels that could not be found so the
// caller can surface them in the [FAIL] log.
TArray<AActor*> ResolveActorList(UWorld* World, const sol::table& InNames, TArray<FString>& OutMissing)
{
	TArray<AActor*> Resolved;
	if (!World) return Resolved;

	for (auto& Pair : InNames)
	{
		if (!Pair.second.is<std::string>()) continue;
		FString Label = NeoLuaStr::ToFString(Pair.second.as<std::string>());
		if (AActor* Found = FindActorByNameOrLabel(World, Label))
		{
			Resolved.Add(Found);
		}
		else
		{
			OutMissing.Add(Label);
		}
	}
	return Resolved;
}

// Resolve "point|spot|directional|sky" (or a class path) to a light subclass.
// Returns nullptr if the input doesn't resolve to a subclass of ALight.
UClass* ResolveLightClass(const FString& In)
{
	if (In.Equals(TEXT("point"), ESearchCase::IgnoreCase))        return APointLight::StaticClass();
	if (In.Equals(TEXT("spot"), ESearchCase::IgnoreCase))         return ASpotLight::StaticClass();
	if (In.Equals(TEXT("directional"), ESearchCase::IgnoreCase))  return ADirectionalLight::StaticClass();
	if (In.Equals(TEXT("sky"), ESearchCase::IgnoreCase))          return ASkyLight::StaticClass();

	UClass* Cls = NeoLuaAsset::Resolve<UClass>(In);
	if (!Cls) Cls = FindObject<UClass>(nullptr, *In);
	if (Cls && Cls->IsChildOf(ALight::StaticClass())) return Cls;
	return nullptr;
}

} // namespace LuaBinding_LevelDesignPrivate

static void BindEditorWorkflow(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace LuaBinding_LevelDesignPrivate;
	// ---- Actor grouping (UActorGroupingUtils) ----

	// group_actors(names) -> group info table or nil
	Lua.set_function("group_actors", [&Session](sol::table InNames, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] group_actors -> no editor world")); return sol::lua_nil; }
		if (!GEditor) { Session.Log(TEXT("[FAIL] group_actors -> no GEditor (UActorGroupingUtils::Get requires it)")); return sol::lua_nil; }

		UActorGroupingUtils* Grouping = UActorGroupingUtils::Get();
		if (!Grouping) { Session.Log(TEXT("[FAIL] group_actors -> UActorGroupingUtils unavailable. Retry from an editor world.")); return sol::lua_nil; }

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() < 2)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] group_actors -> need at least 2 resolved actors (got %d, missing: %s)"),
				Actors.Num(), Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Group Actors")));
		AGroupActor* NewGroup = Grouping->GroupActors(Actors);
		if (!NewGroup)
		{
			Session.Log(TEXT("[FAIL] group_actors -> engine rejected the grouping. Verify every actor is in the same level and not already locked inside another group."));
			return sol::lua_nil;
		}

		sol::table Result = LuaView.create_table();
		Result["name"] = std::string(TCHAR_TO_UTF8(*NewGroup->GetActorLabel()));
		Result["count"] = Actors.Num();

		Session.Log(FString::Printf(TEXT("[OK] group_actors -> '%s' with %d actors"), *NewGroup->GetActorLabel(), Actors.Num()));
		return Result;
	});

	// ungroup_actors(names) -> true or nil
	Lua.set_function("ungroup_actors", [&Session](sol::table InNames, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] ungroup_actors -> no editor world")); return sol::lua_nil; }
		if (!GEditor) { Session.Log(TEXT("[FAIL] ungroup_actors -> no GEditor")); return sol::lua_nil; }

		UActorGroupingUtils* Grouping = UActorGroupingUtils::Get();
		if (!Grouping) { Session.Log(TEXT("[FAIL] ungroup_actors -> UActorGroupingUtils unavailable")); return sol::lua_nil; }

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] ungroup_actors -> no actors resolved (missing: %s)"),
				Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Ungroup Actors")));
		Grouping->UngroupActors(Actors);

		Session.Log(FString::Printf(TEXT("[OK] ungroup_actors -> %d actors"), Actors.Num()));
		return sol::make_object(LuaView, true);
	});

	// ---- Level-to-level transfer (UEditorLevelUtils) ----

	// move_actors_to_level(actor_names, level_name) -> number of moved actors, or nil on failure
	Lua.set_function("move_actors_to_level", [&Session](sol::table InNames, const std::string& LevelName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] move_actors_to_level -> no editor world")); return sol::lua_nil; }

		FString LevelStr = NeoLuaStr::ToFString(LevelName);
		ULevelStreaming* SL = FindStreamingLevelByName(W, LevelStr);
		if (!SL) { Session.Log(FString::Printf(TEXT("[FAIL] move_actors_to_level -> streaming level '%s' not found. Call list_streaming_levels() to see available names."), *LevelStr)); return sol::lua_nil; }

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] move_actors_to_level -> no actors resolved (missing: %s)"),
				Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Move Actors To Level")));
		const int32 Moved = UEditorLevelUtils::MoveActorsToLevel(Actors, SL, /*bWarnAboutReferences=*/false, /*bWarnAboutRenaming=*/false);

		Session.Log(FString::Printf(TEXT("[OK] move_actors_to_level -> %d actor(s) into '%s'"), Moved, *LevelStr));
		return sol::make_object(LuaView, Moved);
	});

	// copy_actors_to_level(actor_names, level_name) -> number of copied actors, or nil on failure
	Lua.set_function("copy_actors_to_level", [&Session](sol::table InNames, const std::string& LevelName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] copy_actors_to_level -> no editor world")); return sol::lua_nil; }

		FString LevelStr = NeoLuaStr::ToFString(LevelName);
		ULevelStreaming* SL = FindStreamingLevelByName(W, LevelStr);
		if (!SL || !SL->GetLoadedLevel())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] copy_actors_to_level -> streaming level '%s' not found or not loaded. Ensure it is loaded (set_streaming_level) before copying."), *LevelStr));
			return sol::lua_nil;
		}

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] copy_actors_to_level -> no actors resolved (missing: %s)"),
				Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Copy Actors To Level")));
		const int32 Copied = UEditorLevelUtils::CopyActorsToLevel(Actors, SL->GetLoadedLevel(), /*bWarnAboutReferences=*/false, /*bWarnAboutRenaming=*/false);

		Session.Log(FString::Printf(TEXT("[OK] copy_actors_to_level -> %d actor(s) into '%s'"), Copied, *LevelStr));
		return sol::make_object(LuaView, Copied);
	});

	// ---- Current-level + streaming-level management ----

	// set_current_level(name) -> true or nil.
	// Uses ULevelEditorSubsystem::SetCurrentLevelByName, which covers both the persistent-level
	// (pass the map short name) and sub-level cases — this is the LCD across the engine's
	// MakeLevelCurrent(ULevel*) and MakeLevelCurrent(ULevelStreaming*) overloads.
	Lua.set_function("set_current_level", [&Session](const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULevelEditorSubsystem* LevelSub = NeoLuaSubsystem::GetEditor<ULevelEditorSubsystem>();
		if (!LevelSub) { Session.Log(TEXT("[FAIL] set_current_level -> ULevelEditorSubsystem unavailable")); return sol::lua_nil; }

		FString LvlName = NeoLuaStr::ToFString(Name);
		if (!LevelSub->SetCurrentLevelByName(FName(*LvlName)))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_current_level -> no loaded level named '%s'. Call list_streaming_levels() to see available names."), *LvlName));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] set_current_level -> '%s'"), *LvlName));
		return sol::make_object(LuaView, true);
	});

	// set_streaming_level_class(name, class) -> streaming level info table, or nil on failure
	Lua.set_function("set_streaming_level_class", [&Session](const std::string& Name, const std::string& ClassName, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] set_streaming_level_class -> no editor world")); return sol::lua_nil; }

		FString LvlName = NeoLuaStr::ToFString(Name);
		ULevelStreaming* SL = FindStreamingLevelByName(W, LvlName);
		if (!SL) { Session.Log(FString::Printf(TEXT("[FAIL] set_streaming_level_class -> streaming level '%s' not found"), *LvlName)); return sol::lua_nil; }

		FString ClassStr = NeoLuaStr::ToFString(ClassName);
		UClass* NewClass = NeoLuaAsset::Resolve<UClass>(ClassStr);
		if (!NewClass) NewClass = FindObject<UClass>(nullptr, *ClassStr);
		if (!NewClass || !NewClass->IsChildOf(ULevelStreaming::StaticClass()))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_streaming_level_class -> '%s' is not a ULevelStreaming subclass (try LevelStreamingDynamic or LevelStreamingAlwaysLoaded)"), *ClassStr));
			return sol::lua_nil;
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Set Streaming Level Class")));
		ULevelStreaming* Updated = UEditorLevelUtils::SetStreamingClassForLevel(SL, NewClass);
		if (!Updated)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_streaming_level_class -> engine failed to swap class for '%s'"), *LvlName));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] set_streaming_level_class -> '%s' now %s"), *LvlName, *NewClass->GetName()));
		return StreamingLevelToTable(LuaView, Updated);
	});

	// create_streaming_level(params) -> streaming level info table, or nil on failure
	//   params: { path = "/Game/Sub", class? = "LevelStreamingDynamic"|"LevelStreamingAlwaysLoaded", move_selected? = false }
	Lua.set_function("create_streaming_level", [&Session](sol::table Params, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] create_streaming_level -> no editor world")); return sol::lua_nil; }

		FString Path = NeoLuaStr::ToFString(Params.get_or<std::string>("path", ""));
		const bool bMoveSelected = Params.get_or("move_selected", false);

		UClass* StreamingClass = ULevelStreamingDynamic::StaticClass();
		if (auto ClassOpt = Params.get<sol::optional<std::string>>("class"))
		{
			FString ClassStr = NeoLuaStr::ToFString(ClassOpt.value());
			UClass* Resolved = NeoLuaAsset::Resolve<UClass>(ClassStr);
			if (!Resolved) Resolved = FindObject<UClass>(nullptr, *ClassStr);
			if (!Resolved || !Resolved->IsChildOf(ULevelStreaming::StaticClass()))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] create_streaming_level -> '%s' is not a ULevelStreaming subclass"), *ClassStr));
				return sol::lua_nil;
			}
			StreamingClass = Resolved;
		}

		// UEditorLevelUtils::CreateNewStreamingLevelForWorld saves the new level
		// package from inside this call (FEditorFileUtils::SaveLevelAs/SaveLevel), so
		// that save always happens while this scope is open. The scope cannot close
		// first because the engine adds the streaming level to the world after the
		// save; the Lua runner defers its save checkpoint until this verb returns
		// (NeoLuaState.cpp, CommitCheckpoint) instead of treating it as a lost scope.
		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Create Streaming Level")));
		ULevelStreaming* NewSL = UEditorLevelUtils::CreateNewStreamingLevel(StreamingClass, Path, bMoveSelected);
		if (!NewSL)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] create_streaming_level(\"%s\") -> engine rejected creation. Verify the path is writable and not already a streaming level."), *Path));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] create_streaming_level -> '%s' (%s)"),
			*NewSL->GetWorldAssetPackageFName().ToString(), *StreamingClass->GetName()));
		return StreamingLevelToTable(LuaView, NewSL);
	});

	// ---- Level editor workflow (ULevelEditorSubsystem) ----

	// save_all_levels() -> true or nil
	Lua.set_function("save_all_levels", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* World = GetEditorWorld();
		if (!World || !GEditor || GEditor->PlayWorld)
		{
			Session.Log(TEXT("[FAIL] save_all_levels -> Requires an editor world outside PIE"));
			return sol::lua_nil;
		}
		TArray<UPackage*> Packages;
		auto AddDirty = [&Packages](UPackage* Package)
		{
			if (Package && Package->IsDirty()) Packages.AddUnique(Package);
		};
		for (ULevel* Level : World->GetLevels())
		{
			if (!Level) continue;
			AddDirty(Level->GetOutermost());
			if (Level->MapBuildData) AddDirty(Level->MapBuildData->GetOutermost());
			// Unlike SaveAllDirtyLevels' map-only dirty predicate, this includes
			// saved actor packages whose actors were deleted while the map stayed clean.
			for (UPackage* External : Level->GetLoadedExternalObjectPackages()) AddDirty(External);
		}
		TArray<FString> DeletedPackageFiles;
		for (UPackage* Package : Packages)
		{
			if (!Session.EnsurePackageEditable(Package, TEXT("save_all_levels"), /*bForceRefresh=*/true))
				return sol::make_object(LuaView, false);
			FString Filename;
			if (UPackage::IsEmptyPackage(Package) && FPackageName::DoesPackageExist(Package->GetName(), &Filename))
				DeletedPackageFiles.Add(MoveTemp(Filename));
		}
		// Native save dispatch handles empty external packages as on-disk deletions.
		if (!UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty=*/true))
		{
			Session.Log(TEXT("[FAIL] save_all_levels -> Package save failed. Check writable paths and source-control status."));
			return sol::lua_nil;
		}
		for (const FString& Filename : DeletedPackageFiles)
			if (IFileManager::Get().FileExists(*Filename))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] save_all_levels -> Deleted actor package remains on disk: %s"), *Filename));
				return sol::lua_nil;
			}

		Session.Log(TEXT("[OK] save_all_levels()"));
		return sol::make_object(LuaView, true);
	});

	// build_lightmaps(opts?) -> true or nil. opts: { quality?="preview|medium|high|production", reflection_captures?=false }
	Lua.set_function("build_lightmaps", [&Session](sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		ULevelEditorSubsystem* LevelSub = NeoLuaSubsystem::GetEditor<ULevelEditorSubsystem>();
		if (!LevelSub) { Session.Log(TEXT("[FAIL] build_lightmaps -> ULevelEditorSubsystem unavailable")); return sol::lua_nil; }

		ELightingBuildQuality Quality = ELightingBuildQuality::Quality_Production;
		bool bReflection = false;
		if (Opts.has_value())
		{
			FString QStr = NeoLuaStr::ToFString(Opts->get_or<std::string>("quality", ""));
			if (QStr.Equals(TEXT("preview"), ESearchCase::IgnoreCase))         Quality = ELightingBuildQuality::Quality_Preview;
			else if (QStr.Equals(TEXT("medium"), ESearchCase::IgnoreCase))     Quality = ELightingBuildQuality::Quality_Medium;
			else if (QStr.Equals(TEXT("high"), ESearchCase::IgnoreCase))       Quality = ELightingBuildQuality::Quality_High;
			else if (QStr.Equals(TEXT("production"), ESearchCase::IgnoreCase)) Quality = ELightingBuildQuality::Quality_Production;

			bReflection = Opts->get_or("reflection_captures", false);
		}

		if (!LevelSub->BuildLightMaps(Quality, bReflection))
		{
			Session.Log(TEXT("[FAIL] build_lightmaps -> engine refused the build. Check that the map has lights and is not in PIE."));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] build_lightmaps(quality=%d, reflection=%s)"),
			static_cast<int32>(Quality), bReflection ? TEXT("true") : TEXT("false")));
		return sol::make_object(LuaView, true);
	});

	// ---- Bulk actor operations (UEditorActorSubsystem) ----

	// select_all_actors() -> number of actors selected, or nil on failure
	Lua.set_function("select_all_actors", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
		UWorld* W = GetEditorWorld();
		if (!ActorSub || !W) { Session.Log(TEXT("[FAIL] select_all_actors -> editor actor subsystem or world unavailable")); return sol::lua_nil; }

		ActorSub->SelectAll(W);

		int32 Count = 0;
		if (GEditor && GEditor->GetSelectedActors()) Count = GEditor->GetSelectedActors()->Num();

		Session.Log(FString::Printf(TEXT("[OK] select_all_actors -> %d selected"), Count));
		return sol::make_object(LuaView, Count);
	});

	// select_actor_children(opts?) -> true. opts: { recurse?=true }
	Lua.set_function("select_actor_children", [&Session](sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
		if (!ActorSub) { Session.Log(TEXT("[FAIL] select_actor_children -> editor actor subsystem unavailable")); return sol::lua_nil; }

		const bool bRecurse = Opts.has_value() ? Opts->get_or("recurse", true) : true;
		ActorSub->SelectAllChildren(bRecurse);

		Session.Log(FString::Printf(TEXT("[OK] select_actor_children(recurse=%s)"), bRecurse ? TEXT("true") : TEXT("false")));
		return sol::make_object(LuaView, true);
	});

	// duplicate_actors(names, opts?) -> array of actor info tables, or nil on failure.
	// opts: { offset? = {x,y,z} }
	Lua.set_function("duplicate_actors", [&Session](sol::table InNames, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] duplicate_actors -> no editor world")); return sol::lua_nil; }

		UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
		if (!ActorSub) { Session.Log(TEXT("[FAIL] duplicate_actors -> editor actor subsystem unavailable")); return sol::lua_nil; }

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] duplicate_actors -> no actors resolved (missing: %s)"),
				Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FVector Offset = FVector::ZeroVector;
		if (Opts.has_value())
		{
			if (auto OffsetTbl = Opts->get<sol::optional<sol::table>>("offset"))
				Offset = TableToVector(*OffsetTbl);
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Duplicate Actors")));
		TArray<AActor*> NewActors = ActorSub->DuplicateActors(Actors, W, Offset);
		if (NewActors.Num() == 0)
		{
			Session.Log(TEXT("[FAIL] duplicate_actors -> duplication returned empty. Check that source actors are in the editor world and not locked."));
			return sol::lua_nil;
		}

		sol::table Result = LuaView.create_table();
		for (int32 i = 0; i < NewActors.Num(); i++)
		{
			if (NewActors[i]) Result[i + 1] = ActorToTable(LuaView, NewActors[i]);
		}

		Session.Log(FString::Printf(TEXT("[OK] duplicate_actors -> %d actor(s)"), NewActors.Num()));
		return Result;
	});

	// convert_actors(names, new_class, opts?) -> number of actors converted, or nil on failure.
	// new_class accepts point|spot|directional|sky for light conversion (routes to the faster
	// ConvertLightActors path), or any AActor subclass path/name for general conversion.
	// opts: { static_mesh_package? = "/Game/Conv" }  -- only used when converting brushes to static meshes
	Lua.set_function("convert_actors", [&Session](sol::table InNames, const std::string& NewClass, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UWorld* W = GetEditorWorld();
		if (!W) { Session.Log(TEXT("[FAIL] convert_actors -> no editor world")); return sol::lua_nil; }

		FString ClassStr = NeoLuaStr::ToFString(NewClass);

		// Light-type shortcut: use ConvertLightActors (operates on current selection).
		if (UClass* LightCls = ResolveLightClass(ClassStr))
		{
			if (!GEditor) { Session.Log(TEXT("[FAIL] convert_actors -> no GEditor (ConvertLightActors needs the editor selection set)")); return sol::lua_nil; }

			TArray<FString> Missing;
			TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
			if (Actors.Num() == 0)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] convert_actors -> no actors resolved (missing: %s)"),
					Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
				return sol::lua_nil;
			}

			// ConvertLightActors reads the current editor selection; drive it via the selection set.
			GEditor->SelectNone(/*bNoteSelectionChange=*/true, /*bDeselectBSPSurfs=*/true);
			int32 SelectedLights = 0;
			for (AActor* A : Actors)
			{
				if (A && A->IsA(ALight::StaticClass()))
				{
					GEditor->SelectActor(A, true, true);
					++SelectedLights;
				}
			}
			if (SelectedLights == 0)
			{
				Session.Log(TEXT("[FAIL] convert_actors -> none of the resolved actors are ALight-derived; cannot run ConvertLightActors"));
				return sol::lua_nil;
			}

			FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Convert Light Actors")));
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			UEditorActorSubsystem::ConvertLightActors(LightCls);
			Session.Log(FString::Printf(TEXT("[OK] convert_actors -> %d light(s) to %s"), SelectedLights, *LightCls->GetName()));
			return sol::make_object(LuaView, SelectedLights);
#else
			Session.Log(TEXT("[FAIL] convert_actors -> light-class shortcut (ConvertLightActors) requires UE 5.7+. Pass an AActor subclass path to use the general convert path."));
			return sol::lua_nil;
#endif
		}

		// General path via UEditorActorSubsystem::ConvertActors.
		UClass* ActorClass = NeoLuaAsset::Resolve<UClass>(ClassStr);
		if (!ActorClass) ActorClass = FindObject<UClass>(nullptr, *ClassStr);
		if (!ActorClass || !ActorClass->IsChildOf(AActor::StaticClass()))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] convert_actors -> '%s' is not an AActor subclass. Pass a class path, short name, or point|spot|directional|sky."), *ClassStr));
			return sol::lua_nil;
		}

		UEditorActorSubsystem* ActorSub = NeoLuaSubsystem::GetEditor<UEditorActorSubsystem>();
		if (!ActorSub) { Session.Log(TEXT("[FAIL] convert_actors -> editor actor subsystem unavailable")); return sol::lua_nil; }

		TArray<FString> Missing;
		TArray<AActor*> Actors = ResolveActorList(W, InNames, Missing);
		if (Actors.Num() == 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] convert_actors -> no actors resolved (missing: %s)"),
				Missing.Num() ? *FString::Join(Missing, TEXT(", ")) : TEXT("none")));
			return sol::lua_nil;
		}

		FString StaticMeshPkg;
		if (Opts.has_value())
		{
			StaticMeshPkg = NeoLuaStr::ToFString(Opts->get_or<std::string>("static_mesh_package", ""));
		}

		FScopedTransaction Transaction(FText::FromString(TEXT("Lua: Convert Actors")));
		TArray<AActor*> Converted = ActorSub->ConvertActors(Actors, ActorClass, StaticMeshPkg);

		Session.Log(FString::Printf(TEXT("[OK] convert_actors -> %d actor(s) to %s"), Converted.Num(), *ActorClass->GetName()));
		return sol::make_object(LuaView, Converted.Num());
	});
}

REGISTER_LUA_BINDING(LevelDesign, LevelDesignDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	BindLevelDesign(Lua, Session);
	BindLayerManagement(Lua, Session);
	BindActorPropertyReading(Lua, Session);
	BindSelectionAndDuplication(Lua, Session);
	BindStreamingLevels(Lua, Session);
	BindLevelManagement(Lua, Session);
	BindComponentManagement(Lua, Session);
	BindEditorWorkflow(Lua, Session);
});

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelInstancesAtomicityTest,"NeoStack.Level.InstancesOrderedAtomicityAndUndo",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FLevelInstancesAtomicityTest::RunTest(const FString& Parameters)
{
 using namespace LuaBinding_LevelDesignPrivate;
 if(!FParse::Param(FCommandLine::Get(),TEXT("NeoStackRunTerrainFixtureTests"))){AddWarning(TEXT("Dedicated fixture flag required"));return true;}
 UWorld* W=GEditor?GEditor->GetEditorWorldContext().World():nullptr;
 if(!W||GEditor->PlayWorld||GUndo)return false;
 auto* LP=W->GetCurrentLevel()->GetPackage();const bool Dirty=LP->IsDirty();TArray<FString> Owned;
 ON_SCOPE_EXIT{GLevelInstancesFailureStage=0;GLevelInstancesFailedPackage.Reset();for(const FString& Id:Owned)if(auto* A=FindObject<AActor>(nullptr,*Id);IsValid(A)&&!A->IsActorBeingDestroyed()){auto* AP=A->GetPackage();if(TestTrue(TEXT("owned instances cleanup"),W->EditorDestroyActor(A,true))&&AP!=LP)AP->SetDirtyFlag(false);}LP->SetDirtyFlag(Dirty);};
 sol::state Lua;Lua.open_libraries(sol::lib::base);TArray<FTransform> Transforms;FString Error;
 auto Parse=[&](const char* Code){Transforms.Reset();sol::protected_function_result R=Lua.safe_script(Code,sol::script_pass_on_error);if(!R.valid())return false;sol::object V=R.get<sol::object>();return ParseLevelInstanceTransforms(V,Transforms,Error);};
 for(const char* Code:{"return {[1]={},[3]={}}","return {{},false}","return {bad={}}","return {{x=0/0}}","return {{scale={x=0}}}","return {{rotation={yaw='4'}}}","return {{location={x=1},x=2}}","return {{location={xx=2}}}","local t={} for i=1,32769 do t[i]={} end return t"})TestFalse(TEXT("strict malformed transform refusal"),Parse(Code));
 if(!TestTrue(TEXT("partial scale accepted"),Parse("return {{scale={x=2}}}")))return false;TestTrue(TEXT("unspecified scale axes default to one"),Transforms[0].GetScale3D().Equals(FVector(2,1,1),0));
 if(!TestTrue(TEXT("ordered legacy and nested parse"),Parse("return {[2]={location={x=44,y=55,z=66},rotation={pitch=10,yaw=20,roll=30},scale={x=-2,y=3,z=4}},[1]={x=11,y=22,z=33}}")))return false;
 TestTrue(TEXT("numeric order independent of table iteration"),Transforms[0].GetLocation().Equals(FVector(11,22,33),0));
 auto* Mesh=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));if(!Mesh)return false;FLuaSessionData Session;
 auto Count=[&](){int32 N=0;for(TActorIterator<AActor> It(W);It;++It)++N;return N;};
 const int32 Before=Count();
 for(int32 Stage:{1,2}){GLevelInstancesFailureStage=Stage;LP->SetDirtyFlag(false);Error.Reset();TestNull(TEXT("injected creation failure"),CreateLevelInstances(W,Mesh,Transforms,TEXT("InstancesFailure"),TEXT(""),Session,Error));TestTrue(TEXT("actual intended failure stage"),Error.Contains(Stage==1?TEXT("after actor creation"):TEXT("after instance creation")));TestEqual(TEXT("no actor leaked"),Count(),Before);TestFalse(TEXT("failed creation restores level dirty"),LP->IsDirty());if(auto* FailedPackage=GLevelInstancesFailedPackage.Get())TestFalse(TEXT("failed external actor package is clean"),FailedPackage->IsDirty());}
 GLevelInstancesFailureStage=0;
 auto* Actor=CreateLevelInstances(W,Mesh,Transforms,TEXT("InstancesNativeFixture"),TEXT(""),Session,Error);
 if(!TestNotNull(TEXT("valid instances create"),Actor)){AddError(Error);return false;}const FString Path=Actor->GetPathName();Owned.Add(Path);const FGuid Guid=Actor->GetActorGuid();
 auto Check=[&](){auto* A=FindObject<AActor>(nullptr,*Path);if(!TestTrue(TEXT("exact live actor identity"),IsValid(A)&&!A->IsActorBeingDestroyed()))return false;TestEqual(TEXT("actor GUID preserved"),A->GetActorGuid(),Guid);auto* C=A->FindComponentByClass<UHierarchicalInstancedStaticMeshComponent>();if(!TestNotNull(TEXT("HISM restored"),C))return false;TestEqual(TEXT("all instances retained"),C->GetInstanceCount(),2);for(int32 I=0;I<2;++I){FTransform T;TestTrue(TEXT("instance transform readable"),C->GetInstanceTransform(I,T,true));TestTrue(TEXT("exact ordered world transform"),T.Equals(Transforms[I],1e-4));}return true;};
 Check();if(!TestTrue(TEXT("Undo instances creation"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("Undo removes owned actor"),Count(),Before);if(!TestTrue(TEXT("Redo instances creation"),GEditor->RedoTransaction()))return false;Check();
 Actor=FindObject<AActor>(nullptr,*Path);if(!Actor)return false;
 {FScopedTransaction Outer(FText::FromString(TEXT("Instances earlier edit")));Actor->Modify();Actor->SetActorLabel(TEXT("EarlierEditMustSurvive"));GLevelInstancesFailureStage=2;TestNull(TEXT("nested injected failure"),CreateLevelInstances(W,Mesh,Transforms,TEXT("NestedFailure"),TEXT(""),Session,Error));TestEqual(TEXT("earlier nested mutation preserved"),Actor->GetActorLabel(),FString(TEXT("EarlierEditMustSurvive")));}
 GLevelInstancesFailureStage=0;TestEqual(TEXT("nested failure leaks no actor"),Count(),Before+1);if(!TestTrue(TEXT("earlier nested Undo preserved"),GEditor->UndoTransaction()))return false;TestEqual(TEXT("earlier label restored independently"),Actor->GetActorLabel(),FString(TEXT("InstancesNativeFixture")));return true;
}
#endif
