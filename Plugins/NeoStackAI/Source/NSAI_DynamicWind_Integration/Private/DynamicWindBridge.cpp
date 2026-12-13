// Copyright 2026 Betide Studio. All Rights Reserved.
#ifndef WITH_NSAI_DYNAMICWIND_INTEGRATION
#define WITH_NSAI_DYNAMICWIND_INTEGRATION 0
#endif
#if WITH_NSAI_DYNAMICWIND_INTEGRATION
#include "DynamicWindBridge.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPathSandbox.h"
#include "Lua/LuaReflectionInvoke.h"
#include "DynamicWindData.h"
#include "DynamicWindImportData.h"
#include "DynamicWindParameters.h"
#include "DynamicWindSkeletalData.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "ImageCore.h"
#include "Interfaces/IPluginManager.h"
#include "JsonObjectConverter.h"
#include "MeshDescription.h"
#include "Misc/EngineVersion.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ReferenceSkeleton.h"
#include "ScopedTransaction.h"
#include "StaticMeshAttributes.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

// Use the shared FNeoOwnedScopedTransaction when available; otherwise fall back
// to a local owned-transaction helper with the same semantics, so this module
// compiles either way.
#if __has_include("Lua/LuaOwnedTransaction.h")
#include "Lua/LuaOwnedTransaction.h"
namespace NSAIDynamicWind { using FOwnedTransaction = FNeoOwnedScopedTransaction; }
#else
namespace NSAIDynamicWind
{
	struct FOwnedTransaction
	{
		const bool bOwnsTransaction;
		FScopedTransaction Transaction;
		explicit FOwnedTransaction(const FText& Title)
			: bOwnsTransaction(GEditor && !GEditor->IsTransactionActive())
			, Transaction(Title)
		{
		}
		void CancelIfOwned() { if (bOwnsTransaction) Transaction.Cancel(); }
		bool OwnsTransaction() const { return bOwnsTransaction; }
	};
}
#endif

#define LOCTEXT_NAMESPACE "NeoStackDynamicWind"

namespace NSAIDynamicWind
{
namespace
{
	const TCHAR* Contract = TEXT("DynamicWind");
	const TCHAR* LibraryPath = TEXT("/Script/DynamicWindEditor.DynamicWindBlueprintLibrary");
	const TCHAR* SubsystemPath = TEXT("/Script/DynamicWind.DynamicWindSubsystem");
	const TCHAR* ConvertFunctionName = TEXT("ConvertPivotPainterTreeToSkeletalMesh");
	const TCHAR* ImportFromFileFunctionName = TEXT("ImportDynamicWindSkeletalDataFromFile");
	constexpr int32 MaxSimulationGroups = 64;

	TMap<FObjectKey, FWindState> GWindCache;

	UWorld* EditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	UWorld* PlayWorld()
	{
		return GEditor ? GEditor->PlayWorld.Get() : nullptr;
	}

	UClass* FindSubsystemClass()
	{
		UClass* Class = FindObject<UClass>(nullptr, SubsystemPath);
		return (Class && Class->IsChildOf(UWorldSubsystem::StaticClass())) ? Class : nullptr;
	}

	bool IsFinite(const FVector& V)
	{
		return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
	}

	bool IsFinite(const FVector4f& V)
	{
		return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z) && FMath::IsFinite(V.W);
	}

	bool IsUnit(float Value)
	{
		return FMath::IsFinite(Value) && Value >= 0.0f && Value <= 1.0f;
	}

	// Pivot Painter 2 parent-index decode, byte-identical to
	// DynamicWindBlueprintLibrary.cpp:155-160 (float32 bits -> half bits - 1024).
	uint32 DecodeParentIndex(const FLinearColor& Pixel)
	{
		const float Alpha = Pixel.A;
		uint32 FloatBits = 0;
		FMemory::Memcpy(&FloatBits, &Alpha, sizeof(uint32));
		const uint32 Sign = ((FloatBits >> 16) & 0x8000);
		const uint32 Exponent = ((static_cast<int32>((FloatBits >> 23) & 0xff) - 127 + 15) << 10);
		const uint32 Mantissa = ((FloatBits >> 13) & 0x3ff);
		const uint32 Bits = (Sign | Exponent | Mantissa);
		return Bits - 1024u;
	}

	// Move a freshly created asset out of its package and let GC collect it.
	// Used when the engine converter refuses after the objects already exist.
	// Only valid when this verb owns the transaction (it was cancelled first):
	// an object that was Modify()ed into a caller's still-open transaction must
	// not be renamed or marked garbage, because a later rollback of that
	// transaction re-toggles the garbage flag (EditorTransaction.cpp:870-877)
	// and resurrects the renamed object in the transient package.
	void DiscardCreated(UObject* Object)
	{
		if (!Object)
		{
			return;
		}
		Object->ClearFlags(RF_Public | RF_Standalone);
		const FName Unique = MakeUniqueObjectName(GetTransientPackage(), Object->GetClass(), TEXT("NSAI_DiscardedWindAsset"));
		Object->Rename(*Unique.ToString(), GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Object->MarkAsGarbage();
	}

	// Roll back an asset this verb created inside a transaction it may not own.
	// Owned: the transaction was cancelled, so the object is renamed away and
	// garbage-collected. Not owned: the object stays in its package (still
	// empty, the outer Undo restores its Modify() record) but loses
	// RF_Public|RF_Standalone so nothing keeps it alive once the outer
	// transaction is discarded; object flags are recorded but never restored by
	// Undo (EditorTransaction.cpp:991), so this does not fight the caller.
	// Either way the asset registry entry (if broadcast) and the package dirty
	// flag are cleared so the editor never offers to save an empty package.
	void RollbackCreated(UObject* Object, bool bOwnsTransaction, bool bRegistered)
	{
		if (!Object)
		{
			return;
		}
		UPackage* Package = Object->GetPackage();
		if (bRegistered)
		{
			FAssetRegistryModule::AssetDeleted(Object);
		}
		if (bOwnsTransaction)
		{
			DiscardCreated(Object);
		}
		else
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
		}
		if (Package && Package != GetTransientPackage())
		{
			Package->SetDirtyFlag(false);
		}
	}

	void ClearDirty(UPackage* Package)
	{
		if (Package && Package != GetTransientPackage())
		{
			Package->SetDirtyFlag(false);
		}
	}

	bool CheckOutputPackage(const FString& PackagePath, bool bOverwrite, const TCHAR* What, FString& OutError)
	{
		if (!FPackageName::IsValidLongPackageName(PackagePath))
		{
			OutError = FString::Printf(TEXT("%s path '%s' is not a valid long package name (use /Game/Folder/AssetName)."), What, *PackagePath);
			return false;
		}
		if (UObject* Existing = FindObject<UObject>(nullptr, *NeoLuaAsset::ToObjectPath(PackagePath)))
		{
			OutError = FString::Printf(TEXT("%s '%s' already exists in memory as %s; delete_asset it first."), What, *PackagePath, *Existing->GetClass()->GetName());
			return false;
		}
		if (!bOverwrite && FPackageName::DoesPackageExist(PackagePath))
		{
			OutError = FString::Printf(TEXT("%s package '%s' already exists on disk; pass overwrite=true or choose another path."), What, *PackagePath);
			return false;
		}
		return true;
	}

	FString FormatName(ETextureSourceFormat Format)
	{
		if (const UEnum* Enum = StaticEnum<ETextureSourceFormat>())
		{
			return Enum->GetNameStringByValue(static_cast<int64>(Format));
		}
		return FString::FromInt(static_cast<int32>(Format));
	}

	// Mirrors the converter's pivot crawl (DynamicWindBlueprintLibrary.cpp:106-221)
	// on the staged mesh description without creating anything, so the
	// unchecked TMap::operator[] walks at cpp:216-220 and cpp:237 can never see
	// a parent pivot that no vertex references.
	bool ValidatePivotGraph(const FMeshDescription& MeshDescription, int32 UVIndex, UTexture2D* Texture, FString& OutError)
	{
		// FImage exposes SizeX/SizeY as public int32 fields (ImageCore.h:141,144);
		// same fields the engine converter reads (DynamicWindBlueprintLibrary.cpp:117-118).
		FImage PivotImage;
		if (!Texture->Source.GetMipImage(PivotImage, 0) || PivotImage.SizeX <= 0 || PivotImage.SizeY <= 0)
		{
			OutError = TEXT("pivot texture source mip 0 could not be read (texture has no editor source data).");
			return false;
		}
		const int32 SizeX = PivotImage.SizeX;
		const int32 SizeY = PivotImage.SizeY;
		const int64 PixelCount = static_cast<int64>(SizeX) * SizeY;

		FStaticMeshConstAttributes Attributes(MeshDescription);
		TVertexInstanceAttributesConstRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		TSet<int32> Used;
		for (const FVertexInstanceID InstanceID : MeshDescription.VertexInstances().GetElementIDs())
		{
			const FVector2f UV = UVs.Get(InstanceID, UVIndex);
			if (!FMath::IsFinite(UV.X) || !FMath::IsFinite(UV.Y))
			{
				OutError = FString::Printf(TEXT("UV channel %d holds a non-finite coordinate on vertex instance %d; the engine converter would assert on it."), UVIndex, InstanceID.GetValue());
				return false;
			}
			if (UV.X >= 0.0f && UV.X < 1.0f && UV.Y >= 0.0f && UV.Y < 1.0f)
			{
				const int32 X = static_cast<int32>(UV.X * SizeX);
				const int32 Y = static_cast<int32>(UV.Y * SizeY);
				Used.Add(X + Y * SizeX);
			}
			else
			{
				Used.Add(0);
			}
		}
		if (Used.IsEmpty())
		{
			OutError = TEXT("mesh has no vertex instances in the pivot UV channel.");
			return false;
		}

		TMap<int32, int32> Parents;
		for (const int32 PivotIndex : Used)
		{
			if (PivotIndex == 0)
			{
				Parents.Add(0, INDEX_NONE);
				continue;
			}
			const int32 X = PivotIndex % SizeX;
			const int32 Y = PivotIndex / SizeX;
			const FLinearColor Pixel = PivotImage.GetOnePixelLinear(X, Y);
			if (!FMath::IsFinite(Pixel.R) || !FMath::IsFinite(Pixel.G) || !FMath::IsFinite(Pixel.B))
			{
				OutError = FString::Printf(TEXT("pivot %d (pixel %d,%d) has a non-finite position."), PivotIndex, X, Y);
				return false;
			}
			const uint32 Decoded = DecodeParentIndex(Pixel);
			const int32 Parent = (Decoded == static_cast<uint32>(PivotIndex)) ? 0 : static_cast<int32>(Decoded);
			if (Parent != 0 && (Parent < 0 || static_cast<int64>(Parent) >= PixelCount))
			{
				OutError = FString::Printf(TEXT("pivot %d (pixel %d,%d) decodes parent index %u outside the %lld-pixel texture: wrong uv_index or not a Pivot Painter 2 'a_ParentIndexInt' texture."), PivotIndex, X, Y, Decoded, PixelCount);
				return false;
			}
			Parents.Add(PivotIndex, Parent);
		}
		Parents.FindOrAdd(0) = INDEX_NONE;

		for (const TPair<int32, int32>& Item : Parents)
		{
			int32 Cursor = Item.Value;
			int32 Steps = 0;
			while (Cursor != INDEX_NONE)
			{
				const int32* Next = Parents.Find(Cursor);
				if (!Next)
				{
					OutError = FString::Printf(TEXT("pivot %d has parent pivot %d that no vertex references; the engine converter reads it unchecked. Check uv_index (mesh UV channel of the pivot UVs) and the pivot texture."), Item.Key, Cursor);
					return false;
				}
				if (++Steps > Parents.Num())
				{
					OutError = FString::Printf(TEXT("pivot %d is part of a parent cycle in the pivot texture."), Item.Key);
					return false;
				}
				Cursor = *Next;
			}
		}
		return true;
	}

	bool StageMeshDescription(const UStaticMesh* StaticMesh, FMeshDescription& OutMesh, bool& bOutHiRes, FString& OutError)
	{
		bOutHiRes = StaticMesh->CloneHiResMeshDescription(OutMesh);
		if (!bOutHiRes && !StaticMesh->CloneMeshDescription(0, OutMesh))
		{
			OutError = FString::Printf(TEXT("static mesh %s has no source geometry (neither hi-res nor LOD0 mesh description)."), *StaticMesh->GetPathName());
			return false;
		}
		if (OutMesh.Triangles().Num() == 0)
		{
			OutError = FString::Printf(TEXT("static mesh %s source geometry has no triangles."), *StaticMesh->GetPathName());
			return false;
		}
		return true;
	}

	int32 CountAssignedBones(const UDynamicWindSkeletalData& Data)
	{
		int32 Count = 0;
		for (const FDynamicWindSimulationGroupBoneLookup& Lookup : Data.SimulationGroupBones)
		{
			Count += Lookup.BoneIndices.Num();
		}
		return Count;
	}

	FDynamicWindParameters ToParameters(const FWindState& State)
	{
		FDynamicWindParameters Parameters;
		Parameters.SimulationCenter = State.SimulationCenter;
		Parameters.SimulationExtents = State.SimulationExtents;
		Parameters.WindDirection = State.WindDirection;
		Parameters.WindSpeed = State.WindSpeed;
		Parameters.WindAmplitude = State.WindAmplitude;
		Parameters.WindTexture = State.WindTexture.IsNull() ? nullptr : Cast<UTexture>(State.WindTexture.TryLoad());
		Parameters.DebugModulation = State.DebugModulation;
		return Parameters;
	}

	bool InvokeUpdateWindParameters(UWorldSubsystem* Subsystem, const FDynamicWindParameters& Parameters, FString& OutError)
	{
		const NeoLuaReflection::FParamSpec Expected[] = { { TEXT("Parameters"), FStructProperty::StaticClass() } };
		UFunction* Function = NeoLuaReflection::FindMemberFunctionChecked(Subsystem, TEXT("UpdateWindParameters"), Expected, Contract, OutError);
		if (!Function)
		{
			return false;
		}
		NeoLuaReflection::FInvocation Call(Subsystem, Function);
		if (!Call.SetStruct(TEXT("Parameters"), TEXT("DynamicWindParameters"), &Parameters, sizeof(FDynamicWindParameters), OutError))
		{
			return false;
		}
		Call.Invoke();
		return true;
	}

	FString UniqueActorLabel(UWorld* World, const FString& Requested)
	{
		TSet<FString> Taken;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			Taken.Add(It->GetActorLabel());
		}
		if (!Taken.Contains(Requested))
		{
			return Requested;
		}
		for (int32 Suffix = 2; Suffix < 100000; ++Suffix)
		{
			const FString Candidate = FString::Printf(TEXT("%s%d"), *Requested, Suffix);
			if (!Taken.Contains(Candidate))
			{
				return Candidate;
			}
		}
		return Requested;
	}
}

// ------------------------------------------------------------------- status

UClass* ResolveBlueprintLibrary(FString& OutError)
{
	return NeoLuaReflection::ResolveClassByPath(LibraryPath, TEXT("DynamicWindEditor"), Contract, OutError);
}

UFunction* ResolveConvertFunction(UClass* Library, FString& OutError)
{
	const NeoLuaReflection::FParamSpec Expected[] = {
		{ TEXT("TreeStaticMesh"), FObjectPropertyBase::StaticClass() },
		{ TEXT("TreePivotPosTexture"), FObjectPropertyBase::StaticClass() },
		{ TEXT("TreePivotUVIndex"), FIntProperty::StaticClass() },
		{ TEXT("TargetSkeletalMesh"), FObjectPropertyBase::StaticClass() },
		{ TEXT("TargetSkeleton"), FObjectPropertyBase::StaticClass() },
		{ NeoLuaReflection::ReturnValueName(), FBoolProperty::StaticClass() },
	};
	return NeoLuaReflection::FindStaticFunctionChecked(Library, ConvertFunctionName, Expected, Contract, OutError);
}

UFunction* ResolveImportFromFileFunction(UClass* Library, FString& OutError)
{
	const NeoLuaReflection::FParamSpec Expected[] = {
		{ TEXT("TargetSkeletalMesh"), FObjectPropertyBase::StaticClass() },
		{ NeoLuaReflection::ReturnValueName(), FBoolProperty::StaticClass() },
	};
	return NeoLuaReflection::FindStaticFunctionChecked(Library, ImportFromFileFunctionName, Expected, Contract, OutError);
}

FStatus QueryStatus()
{
	FStatus Status;
	Status.EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DynamicWind")))
	{
		Status.bPluginFound = true;
		Status.bPluginEnabled = Plugin->IsEnabled();
	}
	Status.bRuntimeModuleLoaded = FModuleManager::Get().IsModuleLoaded(TEXT("DynamicWind"));
	Status.bEditorModuleLoaded = FModuleManager::Get().IsModuleLoaded(TEXT("DynamicWindEditor"));

	FString Error;
	if (UClass* Library = ResolveBlueprintLibrary(Error))
	{
		Status.bLibraryResolved = ResolveConvertFunction(Library, Error) != nullptr && ResolveImportFromFileFunction(Library, Error) != nullptr;
	}
	Status.LibraryError = Status.bLibraryResolved ? FString() : Error;
	Status.bSubsystemClassResolved = FindSubsystemClass() != nullptr;
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("DynamicWind.Enable")))
	{
		Status.bCVarFound = true;
		Status.bCVarEnabled = CVar->GetBool();
	}
	if (UWorld* World = EditorWorld())
	{
		Status.bEditorWorld = true;
		Status.bEditorSubsystem = HasSubsystem(World, &Status.EditorBlendedAmplitude);
	}
	if (UWorld* World = PlayWorld())
	{
		Status.bPieWorld = true;
		Status.bPieSubsystem = HasSubsystem(World, &Status.PieBlendedAmplitude);
	}
	Status.bSupported = Status.bLibraryResolved && Status.bSubsystemClassResolved;
	if (!Status.bSupported)
	{
		if (!Status.bPluginFound)
		{
			Status.Reason = TEXT("DynamicWind plugin not found in this engine (UE 5.7+ only).");
		}
		else if (!Status.bPluginEnabled)
		{
			Status.Reason = TEXT("DynamicWind plugin is disabled; enable it in the .uproject and restart the editor.");
		}
		else if (!Status.LibraryError.IsEmpty())
		{
			Status.Reason = Status.LibraryError;
		}
		else
		{
			Status.Reason = TEXT("UDynamicWindSubsystem class did not resolve.");
		}
	}
	else if (Status.bCVarFound && !Status.bCVarEnabled)
	{
		Status.Reason = TEXT("DynamicWind.Enable is false (read-only CVar): no world subsystem is created, set/get/place are unavailable.");
	}
	return Status;
}

// ------------------------------------------------------------------ convert

bool StageConvert(const FConvertRequest& Request, FConvertStage& Out, FString& OutError)
{
	Out = FConvertStage();
	if (!IsInGameThread())
	{
		OutError = TEXT("dynamic_wind_convert must run on the game thread.");
		return false;
	}
	if (Request.StaticMeshPath.IsEmpty() || Request.TexturePath.IsEmpty() || Request.OutputPath.IsEmpty())
	{
		OutError = TEXT("static_mesh_path, pivot_texture_path and opts.output are required.");
		return false;
	}
	if (Request.UVIndex < 0)
	{
		OutError = TEXT("opts.uv_index is required: the 0-based mesh UV channel that holds the Pivot Painter pivot UVs (the engine only logs an invalid index and then reads out of range).");
		return false;
	}

	Out.StaticMesh = NeoLuaAsset::Resolve<UStaticMesh>(Request.StaticMeshPath);
	if (!Out.StaticMesh)
	{
		OutError = FString::Printf(TEXT("static mesh not found: %s"), *Request.StaticMeshPath);
		return false;
	}
	Out.Texture = NeoLuaAsset::Resolve<UTexture2D>(Request.TexturePath);
	if (!Out.Texture)
	{
		OutError = FString::Printf(TEXT("pivot texture not found or not a Texture2D: %s"), *Request.TexturePath);
		return false;
	}
	if (!Out.Texture->Source.IsValid())
	{
		OutError = FString::Printf(TEXT("pivot texture %s has no editor source data (cooked, stripped or virtual); the converter reads Source mip 0."), *Out.Texture->GetPathName());
		return false;
	}
	Out.TextureFormat = FormatName(Out.Texture->Source.GetFormat());
	Out.TextureSizeX = static_cast<int32>(Out.Texture->Source.GetSizeX());
	Out.TextureSizeY = static_cast<int32>(Out.Texture->Source.GetSizeY());

	Out.OutputPath = NeoLuaAsset::ToPackagePath(Request.OutputPath);
	Out.SkeletonPath = Request.SkeletonPath.IsEmpty() ? Out.OutputPath + TEXT("_Skeleton") : NeoLuaAsset::ToPackagePath(Request.SkeletonPath);
	if (Out.OutputPath.Equals(Out.SkeletonPath, ESearchCase::IgnoreCase))
	{
		OutError = TEXT("output and skeleton paths must differ.");
		return false;
	}
	if (!CheckOutputPackage(Out.OutputPath, Request.bOverwrite, TEXT("output skeletal mesh"), OutError)
		|| !CheckOutputPackage(Out.SkeletonPath, Request.bOverwrite, TEXT("output skeleton"), OutError))
	{
		return false;
	}

	FMeshDescription MeshDescription;
	if (!StageMeshDescription(Out.StaticMesh, MeshDescription, Out.bUsedHiResSource, OutError))
	{
		return false;
	}
	Out.TriangleCount = MeshDescription.Triangles().Num();
	Out.UVChannels = FStaticMeshConstAttributes(MeshDescription).GetVertexInstanceUVs().GetNumChannels();
	if (Request.UVIndex >= Out.UVChannels)
	{
		OutError = FString::Printf(TEXT("uv_index %d is out of range: %s has %d UV channel(s) in its %s source."),
			Request.UVIndex, *Out.StaticMesh->GetPathName(), Out.UVChannels, Out.bUsedHiResSource ? TEXT("hi-res") : TEXT("LOD0"));
		return false;
	}
	if (!ValidatePivotGraph(MeshDescription, Request.UVIndex, Out.Texture, OutError))
	{
		return false;
	}

	Out.Library = ResolveBlueprintLibrary(OutError);
	if (!Out.Library)
	{
		return false;
	}
	Out.Function = ResolveConvertFunction(Out.Library, OutError);
	return Out.Function != nullptr;
}

bool Convert(const FConvertRequest& Request, FConvertResult& OutResult, FString& OutError)
{
	OutResult = FConvertResult();
	FConvertStage Stage;
	if (!StageConvert(Request, Stage, OutError))
	{
		return false;
	}

	// Prepare the reflection call before anything is created so that a
	// contract mismatch on the fixed parameters never leaves packages behind.
	NeoLuaReflection::FInvocation Call(Stage.Library->GetDefaultObject(), Stage.Function);
	if (!Call.SetObject(TEXT("TreeStaticMesh"), Stage.StaticMesh, OutError)
		|| !Call.SetObject(TEXT("TreePivotPosTexture"), Stage.Texture, OutError)
		|| !Call.SetInt(TEXT("TreePivotUVIndex"), Request.UVIndex, OutError))
	{
		return false;
	}

	FOwnedTransaction Txn(LOCTEXT("Convert", "Dynamic Wind: Convert Pivot Painter Tree"));
	UPackage* MeshPackage = CreatePackage(*Stage.OutputPath);
	UPackage* SkeletonPackage = CreatePackage(*Stage.SkeletonPath);
	if (!MeshPackage || !SkeletonPackage)
	{
		Txn.CancelIfOwned();
		ClearDirty(MeshPackage);
		ClearDirty(SkeletonPackage);
		OutError = TEXT("could not create the output packages.");
		return false;
	}
	MeshPackage->FullyLoad();
	SkeletonPackage->FullyLoad();

	const FString MeshName = FPackageName::GetLongPackageAssetName(Stage.OutputPath);
	const FString SkeletonName = FPackageName::GetLongPackageAssetName(Stage.SkeletonPath);
	// The engine demands an EMPTY skeleton and an EMPTY skeletal mesh
	// (DynamicWindBlueprintLibrary.cpp:55-64), so both are created here.
	USkeleton* Skeleton = NewObject<USkeleton>(SkeletonPackage, *SkeletonName, RF_Public | RF_Standalone | RF_Transactional);
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(MeshPackage, *MeshName, RF_Public | RF_Standalone | RF_Transactional);
	if (!Skeleton || !Mesh)
	{
		// Nothing was Modify()ed yet, so both branches may discard outright.
		Txn.CancelIfOwned();
		DiscardCreated(Skeleton);
		DiscardCreated(Mesh);
		ClearDirty(MeshPackage);
		ClearDirty(SkeletonPackage);
		OutError = TEXT("could not create the skeleton or skeletal mesh objects.");
		return false;
	}
	Skeleton->Modify();
	Mesh->Modify();

	bool bConverted = false;
	const bool bInvoked =
		Call.SetObject(TEXT("TargetSkeletalMesh"), Mesh, OutError)
		&& Call.SetObject(TEXT("TargetSkeleton"), Skeleton, OutError);
	if (bInvoked)
	{
		Call.Invoke();
		Call.GetBool(NeoLuaReflection::ReturnValueName(), bConverted, OutError);
	}
	if (!bInvoked || !bConverted || Mesh->GetRefSkeleton().GetRawBoneNum() == 0)
	{
		if (bInvoked && OutError.IsEmpty())
		{
			OutError = bConverted
				? TEXT("engine converter returned true but produced no bones.")
				: TEXT("engine converter refused (see LogDynamicWindBlueprintLibrary in the output log).");
		}
		// Inside a caller's transaction (every Lua verb runs in the
		// execute_script segment transaction) CancelIfOwned is a no-op and the
		// two Modify() records stay in the outer transaction: leave the empty
		// objects in place for the outer Undo. Owned: cancel, then discard.
		Txn.CancelIfOwned();
		RollbackCreated(Mesh, Txn.OwnsTransaction(), /*bRegistered*/ false);
		RollbackCreated(Skeleton, Txn.OwnsTransaction(), /*bRegistered*/ false);
		ClearDirty(MeshPackage);
		ClearDirty(SkeletonPackage);
		return false;
	}

	if (Request.Nanite.IsSet() && (Mesh->GetNaniteSettings().bEnabled != 0) != Request.Nanite.GetValue())
	{
		// NotifyNaniteSettingsChanged (SkeletalMesh.h:979-984, inline, same in
		// 5.7 at :959) raises PostEditChangeProperty(NaniteSettings), one
		// extra skinned-asset build on top of the converter's own
		// FScopedSkeletalMeshPostEditChange.
		FMeshNaniteSettings Settings = Mesh->GetNaniteSettings();
		Settings.bEnabled = Request.Nanite.GetValue();
		Mesh->SetNaniteSettings(Settings);
		Mesh->NotifyNaniteSettingsChanged();
	}

	FAssetRegistryModule::AssetCreated(Skeleton);
	FAssetRegistryModule::AssetCreated(Mesh);
	SkeletonPackage->MarkPackageDirty();
	MeshPackage->MarkPackageDirty();

	OutResult.SkeletalMesh = Mesh;
	OutResult.Skeleton = Skeleton;
	OutResult.BoneCount = Mesh->GetRefSkeleton().GetRawBoneNum();
	for (const FMeshBoneInfo& Bone : Mesh->GetRefSkeleton().GetRawRefBoneInfo())
	{
		// FName("Trunk", N) yields Trunk, Trunk_0, Trunk_1, ... so classify by the plain name.
		const FString Plain = Bone.Name.GetPlainNameString();
		if (Plain == TEXT("Root")) ++OutResult.RootBones;
		else if (Plain == TEXT("Trunk")) ++OutResult.TrunkBones;
		else if (Plain == TEXT("Branch")) ++OutResult.BranchBones;
		else if (Plain == TEXT("Leaf")) ++OutResult.LeafBones;
	}
	OutResult.UVChannels = Stage.UVChannels;
	OutResult.bNaniteEnabled = Mesh->GetNaniteSettings().bEnabled != 0;
	OutResult.bUsedHiResSource = Stage.bUsedHiResSource;
	OutResult.TextureFormat = Stage.TextureFormat;
	return true;
}

// ------------------------------------------------------------------- import

bool LoadImportDataFromFile(const FString& FilePath, FDynamicWindSkeletalImportData& OutData, FString& OutError)
{
	if (FilePath.IsEmpty() || FPaths::IsRelative(FilePath))
	{
		OutError = TEXT("file must be an absolute path to a Dynamic Wind JSON file.");
		return false;
	}
	const FString Absolute = NeoLuaPath::NormalizePath(FilePath);
	if (!NeoLuaPath::IsPathAllowed(Absolute))
	{
		OutError = FString::Printf(TEXT("file path is outside the readable sandbox (project, engine or temp): %s"), *Absolute);
		return false;
	}
	if (!FPaths::FileExists(Absolute))
	{
		OutError = FString::Printf(TEXT("file not found: %s"), *Absolute);
		return false;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Absolute))
	{
		OutError = FString::Printf(TEXT("could not read %s"), *Absolute);
		return false;
	}
	FText FailReason;
	OutData = FDynamicWindSkeletalImportData();
	if (!FJsonObjectConverter::JsonObjectStringToUStruct(Json, &OutData, 0, 0, false, &FailReason))
	{
		OutError = FString::Printf(TEXT("%s is not a valid Dynamic Wind import JSON (keys Joints[{JointName,SimulationGroupIndex}], SimulationGroups[...], bIsGroundCover, GustAttenuation): %s"),
			*Absolute, *FailReason.ToString());
		return false;
	}
	return true;
}

bool BuildAutoGroups(const USkeletalMesh& Mesh, FDynamicWindSkeletalImportData& OutData, FString& OutError)
{
	OutData = FDynamicWindSkeletalImportData();
	for (const FMeshBoneInfo& Bone : Mesh.GetRefSkeleton().GetRawRefBoneInfo())
	{
		const FString Plain = Bone.Name.GetPlainNameString();
		int32 Group = INDEX_NONE;
		if (Plain == TEXT("Trunk")) Group = 0;
		else if (Plain == TEXT("Branch")) Group = 1;
		else if (Plain == TEXT("Leaf")) Group = 2;
		if (Group != INDEX_NONE)
		{
			FDynamicWindJointImportData Joint;
			Joint.JointName = Bone.Name;
			Joint.SimulationGroupIndex = Group;
			OutData.Joints.Add(Joint);
		}
	}
	if (OutData.Joints.IsEmpty())
	{
		OutError = FString::Printf(TEXT("%s has no Trunk*/Branch*/Leaf* bones (auto_groups expects a mesh produced by dynamic_wind_convert); pass joints explicitly."), *Mesh.GetPathName());
		return false;
	}
	FDynamicWindSimulationGroupData Trunk;
	Trunk.Influence = 1.0f;
	Trunk.bIsTrunkGroup = true;
	FDynamicWindSimulationGroupData Branch;
	Branch.Influence = 1.0f;
	FDynamicWindSimulationGroupData Leaf;
	Leaf.Influence = 1.0f;
	OutData.SimulationGroups = { Trunk, Branch, Leaf };
	return true;
}

bool ValidateSimulationGroups(const TArray<FDynamicWindSimulationGroupData>& Groups, FString& OutError)
{
	if (Groups.Num() > MaxSimulationGroups)
	{
		OutError = FString::Printf(TEXT("too many simulation groups (%d > %d)."), Groups.Num(), MaxSimulationGroups);
		return false;
	}
	for (int32 Index = 0; Index < Groups.Num(); ++Index)
	{
		const FDynamicWindSimulationGroupData& Group = Groups[Index];
		if (!IsUnit(Group.Influence) || !IsUnit(Group.MinInfluence) || !IsUnit(Group.MaxInfluence) || !IsUnit(Group.ShiftTop))
		{
			OutError = FString::Printf(TEXT("simulation group %d: influence, min_influence, max_influence and shift_top must be finite numbers in [0,1] (ClampMin/ClampMax metadata on FDynamicWindSimulationGroupData)."), Index);
			return false;
		}
	}
	return true;
}

bool ValidateImportData(const USkeletalMesh& Mesh, const FDynamicWindSkeletalImportData& Data, TArray<FString>& OutUnknownJoints, FString& OutError)
{
	OutUnknownJoints.Reset();
	if (Data.Joints.IsEmpty())
	{
		OutError = TEXT("at least one joint is required.");
		return false;
	}
	const FReferenceSkeleton& Ref = Mesh.GetRefSkeleton();
	int32 MaxGroup = INDEX_NONE;
	for (const FDynamicWindJointImportData& Joint : Data.Joints)
	{
		if (Joint.JointName.IsNone() || Ref.FindRawBoneIndex(Joint.JointName) == INDEX_NONE)
		{
			OutUnknownJoints.AddUnique(Joint.JointName.ToString());
			continue;
		}
		if (Joint.SimulationGroupIndex < 0 || Joint.SimulationGroupIndex >= MaxSimulationGroups)
		{
			OutError = FString::Printf(TEXT("joint %s: group index %d must be in [0,%d)."), *Joint.JointName.ToString(), Joint.SimulationGroupIndex, MaxSimulationGroups);
			return false;
		}
		MaxGroup = FMath::Max(MaxGroup, Joint.SimulationGroupIndex);
	}
	if (!OutUnknownJoints.IsEmpty())
	{
		OutError = FString::Printf(TEXT("unknown joint(s) on %s: %s. Use open_asset(mesh):list('bones') for valid names."), *Mesh.GetPathName(), *FString::Join(OutUnknownJoints, TEXT(", ")));
		return false;
	}
	if (!ValidateSimulationGroups(Data.SimulationGroups, OutError))
	{
		return false;
	}
	if (!FMath::IsFinite(Data.GustAttenuation))
	{
		OutError = TEXT("gust_attenuation must be a finite number.");
		return false;
	}
	return true;
}

bool Import(USkeletalMesh& Mesh, const FDynamicWindSkeletalImportData& Data, FImportResult& OutResult, FString& OutError)
{
	OutResult = FImportResult();
	TArray<FString> Unknown;
	if (!ValidateImportData(Mesh, Data, Unknown, OutError))
	{
		return false;
	}

	FOwnedTransaction Txn(LOCTEXT("Import", "Dynamic Wind: Import Skeletal Data"));
	Mesh.Modify();
	UDynamicWindSkeletalData* UserData = Mesh.GetAssetUserData<UDynamicWindSkeletalData>();
	if (UserData)
	{
		UserData->Modify();
	}
	else
	{
		// Pre-create the user data with RF_Transactional so Undo can remove it;
		// DynamicWind::ImportSkeletalData then takes its "reset existing" branch.
		UserData = NewObject<UDynamicWindSkeletalData>(&Mesh, NAME_None, RF_Transactional);
		UserData->Modify();
		Mesh.AddAssetUserData(UserData);
	}

	UDynamicWindSkeletalData* Result = DynamicWind::ImportSkeletalData(Mesh, Data);
	if (!Result)
	{
		Txn.CancelIfOwned();
		OutError = TEXT("DynamicWind::ImportSkeletalData returned null.");
		return false;
	}
	OutResult.Data = Result;
	OutResult.bEnabled = Result->bIsEnabled;
	OutResult.GroupCount = Result->SimulationGroups.Num();
	OutResult.AssignedBones = CountAssignedBones(*Result);
	OutResult.ChainCount = Result->BoneChains.Num();
	OutResult.Hash = Result->GetSkeletalDataHash();
	return true;
}

// ------------------------------------------------------------ skeletal data

UDynamicWindSkeletalData* FindSkeletalData(USkeletalMesh* Mesh)
{
	return Mesh ? Mesh->GetAssetUserData<UDynamicWindSkeletalData>() : nullptr;
}

bool SetSkeletalData(USkeletalMesh& Mesh, const FSkeletalDataEdit& Edit, FString& OutError)
{
	UDynamicWindSkeletalData* Data = Mesh.GetAssetUserData<UDynamicWindSkeletalData>();
	if (!Data)
	{
		OutError = FString::Printf(TEXT("%s has no Dynamic Wind skeletal data; run dynamic_wind_import first."), *Mesh.GetPathName());
		return false;
	}
	if (!Edit.Enabled.IsSet() && !Edit.GroundCover.IsSet() && !Edit.GustAttenuation.IsSet() && !Edit.SimulationGroups.IsSet())
	{
		OutError = TEXT("nothing to set: pass enabled, ground_cover, gust_attenuation or simulation_groups.");
		return false;
	}
	if (Edit.GustAttenuation.IsSet() && !FMath::IsFinite(Edit.GustAttenuation.GetValue()))
	{
		OutError = TEXT("gust_attenuation must be a finite number.");
		return false;
	}
	if (Edit.SimulationGroups.IsSet() && !ValidateSimulationGroups(Edit.SimulationGroups.GetValue(), OutError))
	{
		return false;
	}

	FOwnedTransaction Txn(LOCTEXT("SetSkeletalData", "Dynamic Wind: Edit Skeletal Data"));
	Mesh.Modify();
	Data->Modify();
	auto Apply = [Data](FName PropertyName, TFunctionRef<void()> Setter)
	{
		FProperty* Property = FindFProperty<FProperty>(UDynamicWindSkeletalData::StaticClass(), PropertyName);
		Data->PreEditChange(Property);
		Setter();
		// PostEditChangeProperty recalculates SkeletalDataHash (DynamicWindSkeletalData.cpp:98-102).
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Data->PostEditChangeProperty(Event);
	};
	if (Edit.Enabled.IsSet())
	{
		Apply(GET_MEMBER_NAME_CHECKED(UDynamicWindSkeletalData, bIsEnabled), [&]() { Data->bIsEnabled = Edit.Enabled.GetValue(); });
	}
	if (Edit.GroundCover.IsSet())
	{
		Apply(GET_MEMBER_NAME_CHECKED(UDynamicWindSkeletalData, bIsGroundCover), [&]() { Data->bIsGroundCover = Edit.GroundCover.GetValue(); });
	}
	if (Edit.GustAttenuation.IsSet())
	{
		Apply(GET_MEMBER_NAME_CHECKED(UDynamicWindSkeletalData, GustAttenuation), [&]() { Data->GustAttenuation = Edit.GustAttenuation.GetValue(); });
	}
	if (Edit.SimulationGroups.IsSet())
	{
		Apply(GET_MEMBER_NAME_CHECKED(UDynamicWindSkeletalData, SimulationGroups), [&]() { Data->SimulationGroups = Edit.SimulationGroups.GetValue(); });
	}
	Mesh.MarkPackageDirty();
	return true;
}

// --------------------------------------------------------------------- wind

UWorld* ResolveWorld(EWindWorld Which, FString& OutError)
{
	if (Which == EWindWorld::PIE)
	{
		UWorld* World = PlayWorld();
		if (!World)
		{
			OutError = TEXT("no PIE world is running (world='pie').");
		}
		return World;
	}
	UWorld* World = EditorWorld();
	if (!World)
	{
		OutError = TEXT("no editor world.");
	}
	return World;
}

UWorldSubsystem* FindSubsystem(UWorld* World, FString& OutError)
{
	if (!World)
	{
		OutError = TEXT("no world.");
		return nullptr;
	}
	UClass* Class = FindSubsystemClass();
	if (!Class)
	{
		OutError = TEXT("unsupported: /Script/DynamicWind.DynamicWindSubsystem did not resolve (DynamicWind plugin disabled or engine older than 5.7).");
		return nullptr;
	}
	UWorldSubsystem* Subsystem = World->GetSubsystemBase(Class);
	if (!Subsystem)
	{
		OutError = FString::Printf(TEXT("unsupported: UDynamicWindSubsystem is absent on world %s (DynamicWind.Enable is a read-only CVar; it must be true at startup)."), *World->GetName());
	}
	return Subsystem;
}

bool QueryBlendedAmplitude(UWorldSubsystem* Subsystem, float& OutValue, FString& OutError)
{
	OutValue = -1.0f;
	const NeoLuaReflection::FParamSpec Expected[] = { { NeoLuaReflection::ReturnValueName(), FFloatProperty::StaticClass() } };
	UFunction* Function = NeoLuaReflection::FindMemberFunctionChecked(Subsystem, TEXT("GetBlendedWindAmplitude"), Expected, Contract, OutError);
	if (!Function)
	{
		return false;
	}
	NeoLuaReflection::FInvocation Call(Subsystem, Function);
	Call.Invoke();
	double Value = -1.0;
	if (!Call.GetFloat(NeoLuaReflection::ReturnValueName(), Value, OutError))
	{
		return false;
	}
	OutValue = static_cast<float>(Value);
	return true;
}

bool HasSubsystem(UWorld* World, float* OutBlendedAmplitude)
{
	FString Error;
	UWorldSubsystem* Subsystem = FindSubsystem(World, Error);
	if (Subsystem && OutBlendedAmplitude)
	{
		QueryBlendedAmplitude(Subsystem, *OutBlendedAmplitude, Error);
	}
	return Subsystem != nullptr;
}

FWindState DefaultWindState()
{
	// Same defaults as a default-constructed FDynamicWindParameters (DynamicWindParameters.h:17-35).
	const FDynamicWindParameters Defaults;
	FWindState State;
	State.SimulationCenter = Defaults.SimulationCenter;
	State.SimulationExtents = Defaults.SimulationExtents;
	State.WindDirection = Defaults.WindDirection;
	State.WindSpeed = Defaults.WindSpeed;
	State.WindAmplitude = Defaults.WindAmplitude;
	State.WindTexture = FSoftObjectPath();
	State.DebugModulation = Defaults.DebugModulation;
	return State;
}

bool SetWind(UWorld* World, const FWindEdit& Edit, FWindState& OutEffective, float& OutBlendedAmplitude, FString& OutError)
{
	OutBlendedAmplitude = -1.0f;
	UWorldSubsystem* Subsystem = FindSubsystem(World, OutError);
	if (!Subsystem)
	{
		return false;
	}

	FWindState Staged = GWindCache.Contains(FObjectKey(World)) ? GWindCache[FObjectKey(World)] : DefaultWindState();
	if (Edit.Direction.IsSet())
	{
		const FVector Direction = Edit.Direction.GetValue();
		if (!IsFinite(Direction) || Direction.IsNearlyZero())
		{
			OutError = TEXT("direction must be a finite, non-zero {x,y,z} vector (it is normalized).");
			return false;
		}
		Staged.WindDirection = Direction.GetSafeNormal();
	}
	if (Edit.Speed.IsSet())
	{
		if (!FMath::IsFinite(Edit.Speed.GetValue()) || Edit.Speed.GetValue() < 0.0f)
		{
			OutError = TEXT("speed must be a finite number >= 0.");
			return false;
		}
		Staged.WindSpeed = Edit.Speed.GetValue();
	}
	if (Edit.Amplitude.IsSet())
	{
		if (!FMath::IsFinite(Edit.Amplitude.GetValue()) || Edit.Amplitude.GetValue() < 0.0f)
		{
			OutError = TEXT("amplitude must be a finite number >= 0.");
			return false;
		}
		Staged.WindAmplitude = Edit.Amplitude.GetValue();
	}
	if (Edit.Center.IsSet())
	{
		if (!IsFinite(Edit.Center.GetValue()))
		{
			OutError = TEXT("center must be a finite {x,y,z} vector.");
			return false;
		}
		Staged.SimulationCenter = Edit.Center.GetValue();
	}
	if (Edit.Extents.IsSet())
	{
		if (!FMath::IsFinite(Edit.Extents.GetValue()) || Edit.Extents.GetValue() <= 0.0f)
		{
			OutError = TEXT("extents must be a finite number > 0.");
			return false;
		}
		Staged.SimulationExtents = Edit.Extents.GetValue();
	}
	if (Edit.Debug.IsSet())
	{
		if (!IsFinite(Edit.Debug.GetValue()))
		{
			OutError = TEXT("debug must be a finite {x,y,z,w} vector.");
			return false;
		}
		Staged.DebugModulation = Edit.Debug.GetValue();
	}
	if (Edit.Texture.IsSet())
	{
		const FString& TexturePath = Edit.Texture.GetValue();
		if (TexturePath.IsEmpty())
		{
			Staged.WindTexture = FSoftObjectPath();
		}
		else
		{
			UTexture* Texture = NeoLuaAsset::Resolve<UTexture>(TexturePath);
			if (!Texture)
			{
				OutError = FString::Printf(TEXT("texture not found or not a UTexture: %s"), *TexturePath);
				return false;
			}
			Staged.WindTexture = FSoftObjectPath(Texture);
		}
	}

	if (!InvokeUpdateWindParameters(Subsystem, ToParameters(Staged), OutError))
	{
		return false;
	}
	GWindCache.Add(FObjectKey(World), Staged);
	OutEffective = Staged;
	FString BlendedError;
	QueryBlendedAmplitude(Subsystem, OutBlendedAmplitude, BlendedError);
	return true;
}

bool GetWind(UWorld* World, FWindState& OutState, bool& bOutFromCache, float& OutBlendedAmplitude, FString& OutError)
{
	OutBlendedAmplitude = -1.0f;
	bOutFromCache = false;
	UWorldSubsystem* Subsystem = FindSubsystem(World, OutError);
	if (!Subsystem)
	{
		return false;
	}
	if (const FWindState* Cached = GWindCache.Find(FObjectKey(World)))
	{
		OutState = *Cached;
		bOutFromCache = true;
	}
	else
	{
		OutState = DefaultWindState();
	}
	FString BlendedError;
	QueryBlendedAmplitude(Subsystem, OutBlendedAmplitude, BlendedError);
	return true;
}

void ClearWindCache()
{
	GWindCache.Reset();
}

// -------------------------------------------------------------------- place

bool Place(const FPlaceRequest& Request, FPlaceResult& OutResult, FString& OutError)
{
	OutResult = FPlaceResult();
	if (!Request.Mesh)
	{
		OutError = TEXT("skeletal mesh is required.");
		return false;
	}
	if (!IsInGameThread())
	{
		OutError = TEXT("dynamic_wind_place must run on the game thread.");
		return false;
	}
	UWorld* World = EditorWorld();
	if (!World || PlayWorld())
	{
		OutError = TEXT("dynamic_wind_place only places into the editor world (stop PIE first).");
		return false;
	}
	if (!Request.ActorTransform.IsValid())
	{
		OutError = TEXT("location/rotation/scale must be finite.");
		return false;
	}
	for (const FTransform& Instance : Request.Instances)
	{
		if (!Instance.IsValid())
		{
			OutError = TEXT("every instance transform must be finite.");
			return false;
		}
	}

	UDynamicWindSkeletalData* WindData = Request.Mesh->GetAssetUserData<UDynamicWindSkeletalData>();
	OutResult.bWindDataEnabled = WindData && WindData->bIsEnabled;
	if (!OutResult.bWindDataEnabled)
	{
		if (Request.bRequireWindData)
		{
			OutError = FString::Printf(TEXT("%s has no enabled Dynamic Wind skeletal data; run dynamic_wind_import first or pass require_wind_data=false."), *Request.Mesh->GetPathName());
			return false;
		}
		OutResult.Warning = FString::Printf(TEXT("%s has no enabled Dynamic Wind skeletal data; the instances will not receive wind until dynamic_wind_import runs."), *Request.Mesh->GetPathName());
	}

	// The default data asset lives next to the mesh, which is only acceptable
	// under /Game: for /Engine (or any other mount) it would create and dirty
	// a package the editor then offers to save into that mount.
	const FString MeshPackageName = Request.Mesh->GetPackage()->GetName();
	if (Request.DataAssetPath.IsEmpty() && !MeshPackageName.StartsWith(TEXT("/Game/")))
	{
		OutError = FString::Printf(TEXT("%s is outside /Game; pass data_asset=/Game/... so the DynamicWindData asset is not created next to it."), *MeshPackageName);
		return false;
	}
	const FString DataPath = Request.DataAssetPath.IsEmpty()
		? MeshPackageName + TEXT("_WindData")
		: NeoLuaAsset::ToPackagePath(Request.DataAssetPath);
	if (!FPackageName::IsValidLongPackageName(DataPath))
	{
		OutError = FString::Printf(TEXT("data_asset path '%s' is not a valid long package name."), *DataPath);
		return false;
	}
	UDynamicWindData* Data = nullptr;
	const FString DataObjectPath = NeoLuaAsset::ToObjectPath(DataPath);
	if (UObject* Existing = FindObject<UObject>(nullptr, *DataObjectPath))
	{
		Data = Cast<UDynamicWindData>(Existing);
		if (!Data)
		{
			OutError = FString::Printf(TEXT("%s exists but is a %s, not a DynamicWindData asset."), *DataObjectPath, *Existing->GetClass()->GetName());
			return false;
		}
	}
	else if (FPackageName::DoesPackageExist(DataPath))
	{
		Data = LoadObject<UDynamicWindData>(nullptr, *DataObjectPath);
		if (!Data)
		{
			OutError = FString::Printf(TEXT("%s exists on disk but did not load as a DynamicWindData asset."), *DataObjectPath);
			return false;
		}
	}

	TArray<FTransform> Instances = Request.Instances;
	if (Instances.IsEmpty())
	{
		Instances.Add(FTransform::Identity);
	}

	FOwnedTransaction Txn(LOCTEXT("Place", "Dynamic Wind: Place Instanced Skinned Mesh"));
	UPackage* CreatedPackage = nullptr;
	if (!Data)
	{
		CreatedPackage = CreatePackage(*DataPath);
		if (!CreatedPackage)
		{
			Txn.CancelIfOwned();
			OutError = FString::Printf(TEXT("could not create package %s"), *DataPath);
			return false;
		}
		CreatedPackage->FullyLoad();
		Data = NewObject<UDynamicWindData>(CreatedPackage, *FPackageName::GetLongPackageAssetName(DataPath), RF_Public | RF_Standalone | RF_Transactional);
		if (!Data)
		{
			Txn.CancelIfOwned();
			ClearDirty(CreatedPackage);
			OutError = TEXT("could not create the DynamicWindData asset.");
			return false;
		}
		// Modify() before registration so Undo of the placement records the
		// asset alongside the actor (Convert does the same for its outputs).
		Data->Modify();
		FAssetRegistryModule::AssetCreated(Data);
		CreatedPackage->MarkPackageDirty();
		OutResult.bCreatedDataAsset = true;
	}

	ULevel* Level = World->GetCurrentLevel();
	if (!Level)
	{
		Level = World->PersistentLevel;
	}
	Level->Modify();
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.OverrideLevel = Level;
	SpawnParameters.ObjectFlags = RF_Transactional;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParameters);
	if (!Actor)
	{
		Txn.CancelIfOwned();
		if (CreatedPackage)
		{
			// AssetCreated was already broadcast: unregister, drop (or leave
			// for the outer Undo when the transaction is not ours) and un-dirty.
			RollbackCreated(Data, Txn.OwnsTransaction(), /*bRegistered*/ true);
			OutResult.bCreatedDataAsset = false;
		}
		OutError = TEXT("SpawnActor failed.");
		return false;
	}
	UInstancedSkinnedMeshComponent* Component = NewObject<UInstancedSkinnedMeshComponent>(Actor, TEXT("InstancedSkinnedMesh"), RF_Transactional);
	Actor->AddInstanceComponent(Component);
	Actor->SetRootComponent(Component);
	Component->SetSkinnedAssetAndUpdate(Request.Mesh);
	Component->SetTransformProvider(Data);
	Component->RegisterComponent();
	Actor->SetActorTransform(Request.ActorTransform);
	TArray<int32> AnimationIndices;
	AnimationIndices.Init(0, Instances.Num());
	Component->AddInstances(Instances, AnimationIndices, false, false);
	const FString Label = UniqueActorLabel(World, Request.Label.IsEmpty() ? TEXT("DW_") + Request.Mesh->GetName() : Request.Label);
	Actor->SetActorLabel(Label);
	Actor->PostEditChange();

	OutResult.Actor = Actor;
	OutResult.Component = Component;
	OutResult.Data = Data;
	OutResult.InstanceCount = Component->GetInstanceCount();
	return true;
}

} // namespace NSAIDynamicWind

#undef LOCTEXT_NAMESPACE
#endif // WITH_NSAI_DYNAMICWIND_INTEGRATION
