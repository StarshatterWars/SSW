// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native surface of the Dynamic Wind integration. Every Lua verb is a thin
// parser over one of these functions so the automation tests can exercise
// the same code paths (validation, transactions, reflection contract) without
// a Lua state. Nothing here includes DynamicWindSubsystem.h (it pulls the
// plugin's Internal DynamicWindLog.h) or the private Blueprint library
// header: both are reached by reflection.
#pragma once

#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "UObject/SoftObjectPath.h"
#include "DynamicWindImportData.h"
#include "DynamicWindSkeletalData.h"

class AActor;
class UClass;
class UDynamicWindData;
class UFunction;
class UInstancedSkinnedMeshComponent;
class USkeletalMesh;
class USkeleton;
class UStaticMesh;
class UTexture2D;
class UWorld;
class UWorldSubsystem;

namespace NSAIDynamicWind
{
	// ---------------------------------------------------------------- status
	struct FStatus
	{
		FString EngineVersion;
		bool bPluginFound = false;
		bool bPluginEnabled = false;
		bool bRuntimeModuleLoaded = false;
		bool bEditorModuleLoaded = false;
		bool bLibraryResolved = false;      // /Script/DynamicWindEditor.DynamicWindBlueprintLibrary + both UFUNCTIONs
		FString LibraryError;
		bool bSubsystemClassResolved = false; // /Script/DynamicWind.DynamicWindSubsystem
		bool bCVarFound = false;
		bool bCVarEnabled = false;          // DynamicWind.Enable (ECVF_ReadOnly)
		bool bEditorWorld = false;
		bool bEditorSubsystem = false;
		float EditorBlendedAmplitude = -1.0f;
		bool bPieWorld = false;
		bool bPieSubsystem = false;
		float PieBlendedAmplitude = -1.0f;
		bool bSupported = false;            // library + subsystem class resolved
		FString Reason;                     // human-readable reason when !bSupported
	};
	FStatus QueryStatus();

	// Reflection contract for UDynamicWindBlueprintLibrary (private header,
	// DynamicWindEditor). Returns the class or nullptr with a structured error.
	UClass* ResolveBlueprintLibrary(FString& OutError);
	UFunction* ResolveConvertFunction(UClass* Library, FString& OutError);
	UFunction* ResolveImportFromFileFunction(UClass* Library, FString& OutError);

	// --------------------------------------------------------------- convert
	struct FConvertRequest
	{
		FString StaticMeshPath;
		FString TexturePath;
		int32 UVIndex = -1;                 // required, 0-based mesh UV channel holding pivot UVs
		FString OutputPath;                 // /Game/.../SK_Tree (package path)
		FString SkeletonPath;               // optional, default <OutputPath>_Skeleton
		TOptional<bool> Nanite;             // flip NaniteSettings.bEnabled on the converted mesh
		bool bOverwrite = false;            // allow an on-disk package at the output path
	};

	// Everything the engine converter skips or only logs is checked here
	// before any package or object exists.
	struct FConvertStage
	{
		UStaticMesh* StaticMesh = nullptr;
		UTexture2D* Texture = nullptr;
		FString OutputPath;
		FString SkeletonPath;
		int32 UVChannels = 0;
		bool bUsedHiResSource = false;
		int32 TriangleCount = 0;
		FString TextureFormat;
		int32 TextureSizeX = 0;
		int32 TextureSizeY = 0;
		UClass* Library = nullptr;
		UFunction* Function = nullptr;
	};
	bool StageConvert(const FConvertRequest& Request, FConvertStage& OutStage, FString& OutError);

	struct FConvertResult
	{
		USkeletalMesh* SkeletalMesh = nullptr;
		USkeleton* Skeleton = nullptr;
		int32 BoneCount = 0;
		int32 RootBones = 0;
		int32 TrunkBones = 0;
		int32 BranchBones = 0;
		int32 LeafBones = 0;
		int32 UVChannels = 0;
		bool bNaniteEnabled = false;
		bool bUsedHiResSource = false;
		FString TextureFormat;
	};
	bool Convert(const FConvertRequest& Request, FConvertResult& OutResult, FString& OutError);

	// ---------------------------------------------------------------- import
	// Headless equivalent of UDynamicWindBlueprintLibrary::ImportDynamicWindSkeletalDataFromFile:
	// FFileHelper::LoadFileToString + FJsonObjectConverter::JsonObjectStringToUStruct
	// (DynamicWindBlueprintLibrary.cpp:365-368) without the modal file dialog.
	bool LoadImportDataFromFile(const FString& FilePath, FDynamicWindSkeletalImportData& OutData, FString& OutError);

	// Derives groups from the converter's bone names: Trunk* -> group 0
	// (trunk, influence 1), Branch* -> group 1, Leaf* -> group 2. Root is skipped.
	bool BuildAutoGroups(const USkeletalMesh& Mesh, FDynamicWindSkeletalImportData& OutData, FString& OutError);

	// Refuses on the first bad entry: unknown joint names (listed in
	// OutUnknownJoints), negative group indices, influences outside [0,1],
	// non-finite gust attenuation.
	bool ValidateImportData(const USkeletalMesh& Mesh, const FDynamicWindSkeletalImportData& Data, TArray<FString>& OutUnknownJoints, FString& OutError);
	bool ValidateSimulationGroups(const TArray<FDynamicWindSimulationGroupData>& Groups, FString& OutError);

	struct FImportResult
	{
		UDynamicWindSkeletalData* Data = nullptr;
		bool bEnabled = false;
		int32 GroupCount = 0;
		int32 AssignedBones = 0;
		int32 ChainCount = 0;
		uint64 Hash = 0;
	};
	// Validates, then Modify()s the mesh and its (pre-created, transactional)
	// user data before DynamicWind::ImportSkeletalData so Undo restores the
	// previous state (the engine only calls Modify() after mutating).
	bool Import(USkeletalMesh& Mesh, const FDynamicWindSkeletalImportData& Data, FImportResult& OutResult, FString& OutError);

	// --------------------------------------------------------- skeletal data
	UDynamicWindSkeletalData* FindSkeletalData(USkeletalMesh* Mesh);

	struct FSkeletalDataEdit
	{
		TOptional<bool> Enabled;
		TOptional<bool> GroundCover;
		TOptional<float> GustAttenuation;
		TOptional<TArray<FDynamicWindSimulationGroupData>> SimulationGroups;
	};
	bool SetSkeletalData(USkeletalMesh& Mesh, const FSkeletalDataEdit& Edit, FString& OutError);

	// ------------------------------------------------------------------ wind
	enum class EWindWorld : uint8 { Editor, PIE };
	UWorld* ResolveWorld(EWindWorld Which, FString& OutError);
	// Returns the UDynamicWindSubsystem instance (as its UWorldSubsystem base) or
	// nullptr with an "unsupported" error when the class or instance is absent.
	UWorldSubsystem* FindSubsystem(UWorld* World, FString& OutError);
	bool HasSubsystem(UWorld* World, float* OutBlendedAmplitude = nullptr);
	// UDynamicWindSubsystem::GetBlendedWindAmplitude via reflection (-1 until simulated).
	bool QueryBlendedAmplitude(UWorldSubsystem* Subsystem, float& OutValue, FString& OutError);

	// Mirror of FDynamicWindParameters without object references, so the
	// per-world cache never keeps a texture alive.
	struct FWindState
	{
		FVector SimulationCenter = FVector::ZeroVector;
		float SimulationExtents = 1.0f;
		FVector WindDirection = FVector::ForwardVector;
		float WindSpeed = 15.0f;
		float WindAmplitude = 1.0f;
		FSoftObjectPath WindTexture;
		FVector4f DebugModulation = FVector4f::Zero();
	};
	FWindState DefaultWindState();

	struct FWindEdit
	{
		TOptional<FVector> Direction;
		TOptional<float> Speed;
		TOptional<float> Amplitude;
		TOptional<FVector> Center;
		TOptional<float> Extents;
		TOptional<FString> Texture;       // "" clears the texture
		TOptional<FVector4f> Debug;
	};
	// Stages a copy of the cached state (engine defaults when never set),
	// validates every key, then UDynamicWindSubsystem::UpdateWindParameters
	// (reflection). Not transactional: the engine only enqueues a render command.
	bool SetWind(UWorld* World, const FWindEdit& Edit, FWindState& OutEffective, float& OutBlendedAmplitude, FString& OutError);
	// Returns the last state NeoStack applied (bOutFromCache) or the defaults.
	// The engine has no getter; a scene recreate resets the provider silently.
	bool GetWind(UWorld* World, FWindState& OutState, bool& bOutFromCache, float& OutBlendedAmplitude, FString& OutError);
	void ClearWindCache();

	// ----------------------------------------------------------------- place
	struct FPlaceRequest
	{
		USkeletalMesh* Mesh = nullptr;
		FString Label;
		FTransform ActorTransform = FTransform::Identity;
		TArray<FTransform> Instances;      // component-local; empty -> one identity instance
		FString DataAssetPath;             // optional UDynamicWindData asset; default <mesh package>_WindData
		bool bRequireWindData = true;
	};
	struct FPlaceResult
	{
		AActor* Actor = nullptr;
		UInstancedSkinnedMeshComponent* Component = nullptr;
		UDynamicWindData* Data = nullptr;
		bool bCreatedDataAsset = false;
		int32 InstanceCount = 0;
		bool bWindDataEnabled = false;
		FString Warning;
	};
	// Spawns a plain AActor with a UInstancedSkinnedMeshComponent root, assigns
	// the mesh and a UDynamicWindData transform provider, adds the instances.
	// Only engine classes reach the level.
	bool Place(const FPlaceRequest& Request, FPlaceResult& OutResult, FString& OutError);
}

#endif // WITH_NSAI_DYNAMICWIND_INTEGRATION
