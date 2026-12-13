// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaCoroutineAwait.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/PlaytestSelectors.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "Lua/NeoLuaState.h"
#include "Tools/NeoStackToolBase.h"
#include "Tools/NeoStackToolUtils.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/UnrealEdEngine.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Slate/SceneViewport.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformTime.h"
#include "IAssetViewport.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "LevelEditor.h"
#include "Misc/Base64.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/StructOnScope.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"
#include "UnrealEngine.h"
#include "UnrealEdGlobals.h"
#include "ViewportClient.h"
#include "Widgets/SViewport.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
#include "Engine/StaticMesh.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "RHI.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/WorldPartition.h"
#endif

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

FWorldContext* UE::NeoStack::Playtest::ResolvePIEWorldContext(
	const TOptional<int32>& PIEInstance)
{
	if (PIEInstance.IsSet())
	{
		if (!GEngine)
		{
			return nullptr;
		}

		FWorldContext* Context =
			GEngine->GetWorldContextFromPIEInstance(PIEInstance.GetValue());
		return Context && Context->WorldType == EWorldType::PIE
			? Context
			: nullptr;
	}

	return GUnrealEd ? GUnrealEd->GetPIEWorldContext() : nullptr;
}

UWorld* UE::NeoStack::Playtest::ResolvePIEWorld(
	const TOptional<int32>& PIEInstance)
{
	if (FWorldContext* Context = ResolvePIEWorldContext(PIEInstance))
	{
		return Context->World();
	}
	return nullptr;
}

namespace
{
	struct FPlaytestTerrainPreflight
	{
		bool bMissingSM6 = false;
		int32 LoadedNaniteMeshCount = 0;
		int32 NanitePipelineCount = 0;
		int32 UnloadedCompiledSectionCount = 0;
		FString RequiredFormat;
		bool IsBlocked() const { return bMissingSM6 && (LoadedNaniteMeshCount > 0 || NanitePipelineCount > 0); }
	};

	bool IsUncheckedTerrainMapOverride(const FPlaytestTerrainPreflight& Risk, const FString& Map, UWorld* SourceWorld)
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8 && PLATFORM_WINDOWS
		return Risk.bMissingSM6 && !Map.IsEmpty() &&
			(!SourceWorld || FPackageName::ObjectPathToPackageName(Map) != SourceWorld->GetOutermost()->GetName());
#else
		return false;
#endif
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
	bool MissingD3DSM6(const TArray<FString>& D3D11, const TArray<FString>& D3D12, const TArray<FString>& Legacy)
	{
		// Mirrors UStaticMesh::CheckForMissingShaderModels, including its legacy
		// TargetedRHIs SM6 compatibility path (StaticMesh.cpp:8413-8474).
		return (D3D11.Num() + D3D12.Num() > 0) && !D3D12.Contains(TEXT("PCD3D_SM6")) && !Legacy.Contains(TEXT("PCD3D_SM6"));
	}

	bool PipelineUsesNanite(UObject* Pipeline)
	{
		if (!Pipeline) return false;
		FArrayProperty* Array = FindFProperty<FArrayProperty>(Pipeline->GetClass(), TEXT("Transformers"));
		FStructProperty* Inner = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
		if (!Inner || Inner->Struct != FInstancedStruct::StaticStruct() || Inner->GetSize() != sizeof(FInstancedStruct)) return false;
		FScriptArrayHelper Entries(Array, Array->ContainerPtrToValuePtr<void>(Pipeline));
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			const auto* Entry = reinterpret_cast<const FInstancedStruct*>(Entries.GetRawPtr(Index));
			if (!Entry->IsValid()) continue;
			const FString TypePath = Entry->GetScriptStruct()->GetPathName();
			if (TypePath != TEXT("/Script/MeshPartitionEditor.StaticMeshTransformer")) continue;
			const FBoolProperty* Nanite = FindFProperty<FBoolProperty>(Entry->GetScriptStruct(), TEXT("bUseNanite"));
			if (Nanite && Nanite->GetPropertyValue_InContainer(Entry->GetMemory())) return true;
		}
		return false;
	}

	bool DefinitionUsesNanite(UObject* Definition)
	{
		if (!Definition) return false;
		FArrayProperty* Variants = FindFProperty<FArrayProperty>(Definition->GetClass(), TEXT("CompiledSectionBuildVariants"));
		FStructProperty* Inner = Variants ? CastField<FStructProperty>(Variants->Inner) : nullptr;
		if (!Inner) return false;
		FObjectPropertyBase* Pipeline = FindFProperty<FObjectPropertyBase>(Inner->Struct, TEXT("TransformerPipeline"));
		if (!Pipeline) return false;
		FScriptArrayHelper Entries(Variants, Variants->ContainerPtrToValuePtr<void>(Definition));
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
			if (PipelineUsesNanite(Pipeline->GetObjectPropertyValue_InContainer(Entries.GetRawPtr(Index)))) return true;
		return false;
	}
#endif

	FPlaytestTerrainPreflight InspectTerrainPIERisk(UWorld* World)
	{
		FPlaytestTerrainPreflight Result;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8 && PLATFORM_WINDOWS
		if (!World || !GConfig) return Result;
		const TCHAR* Section = TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings");
		TArray<FString> Legacy;
		GConfig->GetArray(Section, TEXT("TargetedRHIs"), Legacy, GEngineIni);
		if (IsVulkanPlatform(GMaxRHIShaderPlatform))
		{
			TArray<FString> Formats;
			GConfig->GetArray(Section, TEXT("VulkanTargetedShaderFormats"), Formats, GEngineIni);
			Result.RequiredFormat = TEXT("SF_VULKAN_SM6");
			Result.bMissingSM6 = !Formats.IsEmpty() && !Formats.Contains(Result.RequiredFormat) && !Legacy.Contains(Result.RequiredFormat);
		}
		else
		{
			TArray<FString> D3D11, D3D12;
			GConfig->GetArray(Section, TEXT("D3D11TargetedShaderFormats"), D3D11, GEngineIni);
			GConfig->GetArray(Section, TEXT("D3D12TargetedShaderFormats"), D3D12, GEngineIni);
			Result.RequiredFormat = TEXT("PCD3D_SM6");
			Result.bMissingSM6 = MissingD3DSM6(D3D11, D3D12, Legacy);
		}
		// Only embedded meshes can retain their PIE actor/world through Outer.
		// Ordinary content-package Nanite assets do not trigger this guard.
		ForEachObjectWithOuter(World, [&Result](UObject* Object)
		{
			if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
				if (Mesh->IsNaniteEnabled()) ++Result.LoadedNaniteMeshCount;
		}, EGetObjectsFlags::IncludeNestedObjects);
		UClass* TerrainClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.MeshPartition"));
		if (TerrainClass)
		{
			for (TActorIterator<AActor> It(World, TerrainClass); It; ++It)
			{
				FObjectPropertyBase* Definition = FindFProperty<FObjectPropertyBase>(It->GetClass(), TEXT("MegaMeshDefinition"));
				if (Definition && DefinitionUsesNanite(Definition->GetObjectPropertyValue_InContainer(*It))) ++Result.NanitePipelineCount;
			}
		}
		if (UWorldPartition* Partition = World->GetWorldPartition())
		{
			for (FActorDescContainerInstanceCollection::TIterator<> It(Partition); It; ++It)
				if (It->GetNativeClass().ToString() == TEXT("/Script/MeshPartition.CompiledSection") && !It->GetActor())
					++Result.UnloadedCompiledSectionCount;
		}
#endif
		return Result;
	}

	sol::table MakeTerrainPreflightTable(sol::this_state S, const FPlaytestTerrainPreflight& Risk)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		Result["ok"] = !Risk.IsBlocked();
		Result["queued"] = false;
		Result["status"] = Risk.IsBlocked() ? "missing_nanite_sm6" : "ready";
		Result["missing_sm6"] = Risk.bMissingSM6;
		Result["required_format"] = TCHAR_TO_UTF8(*Risk.RequiredFormat);
		Result["loaded_nanite_mesh_count"] = Risk.LoadedNaniteMeshCount;
		Result["nanite_pipeline_count"] = Risk.NanitePipelineCount;
		Result["unloaded_compiled_section_count"] = Risk.UnloadedCompiledSectionCount;
		Result["message"] = Risk.IsBlocked()
			? "PIE refused: world-embedded Nanite meshes or Mesh Terrain compiled pipelines require SM6 target configuration. UE 5.8's missing-SM6 notification can retain a PIE mesh and crash on stop. Enable the required SM6 shader format and restart, or use non-Nanite terrain output. Unloaded section count alone does not cause refusal."
			: "No demonstrated Nanite notification retention risk found in the active editor world; this is not full rendering or unloaded-asset certification.";
		return Result;
	}

	constexpr int32 DefaultObserveMaxDimension = 1024;
	constexpr int32 MaxObserveDimension = 2048;
	constexpr int32 DefaultObserveWaitMs = 150;
	constexpr int32 MaxObserveWaitMs = 5000;
	constexpr int32 MaxWaitFrames = 6000;
	constexpr double DefaultLateJoinTimeoutSeconds = 30.0;
	constexpr double MaxLateJoinTimeoutSeconds = 120.0;
	constexpr int32 MaxPIEInstances = 10;
	bool GLateJoinRequestInFlight = false;

	enum class EPlaytestCaptureMode : uint8
	{
		Scene,
		PlayerView,
	};

	struct FPlaytestInputTarget
	{
		FViewport* Viewport = nullptr;
		FViewportClient* Client = nullptr;
		UGameViewportClient* GameViewportClient = nullptr;
		UWorld* World = nullptr;
		int32 PIEInstance = INDEX_NONE;
	};

	FString GetPlaytestMode()
	{
		if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
		{
			return TEXT("none");
		}

		return GUnrealEd->IsSimulatingInEditor() ? TEXT("simulate") : TEXT("pie");
	}

	UWorld* GetPIEWorld()
	{
		return UE::NeoStack::Playtest::ResolvePIEWorld();
	}

	FWorldContext* ResolvePIEWorldContext(const TOptional<int32>& PIEInstance)
	{
		return UE::NeoStack::Playtest::ResolvePIEWorldContext(PIEInstance);
	}

	const TCHAR* NetModeName(ENetMode NetMode)
	{
		switch (NetMode)
		{
		case NM_Standalone:      return TEXT("standalone");
		case NM_DedicatedServer: return TEXT("dedicated_server");
		case NM_ListenServer:    return TEXT("listen_server");
		case NM_Client:          return TEXT("client");
		default:                 return TEXT("unknown");
		}
	}

	bool TryReadOptionalInteger(
		const sol::table& Opts,
		const char* Key,
		int32 MinValue,
		int32 MaxValue,
		TOptional<int32>& OutValue,
		FString& OutError)
	{
		sol::object ValueObject = Opts[Key];
		if (!ValueObject.valid() || ValueObject == sol::lua_nil)
		{
			OutValue.Reset();
			return true;
		}

		double Value = 0.0;
		if (ValueObject.is<int>())
		{
			Value = static_cast<double>(ValueObject.as<int>());
		}
		else if (ValueObject.is<double>())
		{
			Value = ValueObject.as<double>();
		}
		else
		{
			OutError = FString::Printf(
				TEXT("%s must be an integer."), UTF8_TO_TCHAR(Key));
			return false;
		}

		if (!FMath::IsFinite(Value)
			|| Value != FMath::TruncToDouble(Value)
			|| Value < static_cast<double>(MinValue)
			|| Value > static_cast<double>(MaxValue))
		{
			OutError = FString::Printf(
				TEXT("%s must be an integer from %d through %d."),
				UTF8_TO_TCHAR(Key), MinValue, MaxValue);
			return false;
		}

		OutValue = static_cast<int32>(Value);
		return true;
	}

	bool TryReadPIEInstance(
		const sol::table& Opts,
		TOptional<int32>& OutPIEInstance,
		FString& OutError)
	{
		return TryReadOptionalInteger(
			Opts,
			"pie_instance",
			0,
			MAX_int32,
			OutPIEInstance,
			OutError);
	}

	bool TryReadCaptureMode(
		const sol::table& Opts,
		EPlaytestCaptureMode& OutMode,
		FString& OutError)
	{
		const sol::object ValueObject = Opts["capture_mode"];
		if (!ValueObject.valid() || ValueObject == sol::lua_nil)
		{
			return true;
		}
		if (!ValueObject.is<std::string>())
		{
			OutError = TEXT("capture_mode must be 'scene' or 'player_view'.");
			return false;
		}

		const FString Value = NeoLuaStr::ToFString(ValueObject.as<std::string>()).ToLower();
		if (Value == TEXT("scene"))
		{
			OutMode = EPlaytestCaptureMode::Scene;
			return true;
		}
		if (Value == TEXT("player_view"))
		{
			OutMode = EPlaytestCaptureMode::PlayerView;
			return true;
		}

		OutError = FString::Printf(
			TEXT("Unknown capture_mode '%s'. Expected 'scene' or 'player_view'."),
			*Value);
		return false;
	}

	bool HasOption(const sol::table& Opts, const char* Key)
	{
		const sol::object Value = Opts[Key];
		return Value.valid() && Value != sol::lua_nil;
	}

	bool TryReadOptionalBool(
		const sol::table& Opts,
		const char* Key,
		TOptional<bool>& OutValue,
		FString& OutError)
	{
		const sol::object Value = Opts[Key];
		if (!Value.valid() || Value == sol::lua_nil)
		{
			OutValue.Reset();
			return true;
		}
		if (!Value.is<bool>())
		{
			OutError = FString::Printf(
				TEXT("%s must be a boolean."), UTF8_TO_TCHAR(Key));
			return false;
		}
		OutValue = Value.as<bool>();
		return true;
	}

	bool TryParsePlayNetMode(
		const FString& Value,
		EPlayNetMode& OutMode)
	{
		const FString Normalized = Value.ToLower();
		if (Normalized == TEXT("standalone"))
		{
			OutMode = PIE_Standalone;
			return true;
		}
		if (Normalized == TEXT("listen_server")
			|| Normalized == TEXT("listenserver")
			|| Normalized == TEXT("listen"))
		{
			OutMode = PIE_ListenServer;
			return true;
		}
		if (Normalized == TEXT("client"))
		{
			OutMode = PIE_Client;
			return true;
		}
		return false;
	}

	const TCHAR* PlayNetModeName(EPlayNetMode Mode)
	{
		switch (Mode)
		{
		case PIE_Standalone:   return TEXT("standalone");
		case PIE_ListenServer: return TEXT("listen_server");
		case PIE_Client:       return TEXT("client");
		default:               return TEXT("unknown");
		}
	}

	bool MatchesExactClassSelector(const UObject* Object, const FString& Selector)
	{
		if (!Object || Selector.IsEmpty())
		{
			return Selector.IsEmpty();
		}

		const UClass* Class = Object->GetClass();
		return Class->GetName().Equals(Selector, ESearchCase::CaseSensitive)
			|| Class->GetPathName().Equals(Selector, ESearchCase::CaseSensitive);
	}

	sol::table MakeVectorTable(sol::state_view Lua, const FVector& Value)
	{
		sol::table Result = Lua.create_table();
		Result["x"] = Value.X;
		Result["y"] = Value.Y;
		Result["z"] = Value.Z;
		return Result;
	}

	sol::table MakeRotatorTable(sol::state_view Lua, const FRotator& Value)
	{
		sol::table Result = Lua.create_table();
		Result["pitch"] = Value.Pitch;
		Result["yaw"] = Value.Yaw;
		Result["roll"] = Value.Roll;
		return Result;
	}

	sol::table ReadPlaytestState(const sol::table& Opts, sol::this_state S)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = "invalid_request";

		NeoPlaytestSel::FActorSelector Selector;
		FString SelectorError;
		if (!NeoPlaytestSel::ParseActorSelector(Opts, Selector, SelectorError))
		{
			Result["message"] = TCHAR_TO_UTF8(*SelectorError);
			return Result;
		}
		if (!Selector.HasActorSelector())
		{
			Result["message"] = "playtest_read_state requires actor, label, class, or tag.";
			return Result;
		}

		NeoPlaytestSel::FResolved Resolved;
		const NeoPlaytestSel::EResolve Outcome = NeoPlaytestSel::ResolveActor(Selector, Resolved);
		if (Outcome == NeoPlaytestSel::EResolve::NoPIE)
		{
			Result["status"] = "no_pie";
			Result["message"] = Selector.PIEInstance.IsSet()
				? TCHAR_TO_UTF8(*FString::Printf(
					TEXT("No active PIE world found for pie_instance %d."),
					Selector.PIEInstance.GetValue()))
				: "No active Play In Editor session. Call playtest_start() first.";
			return Result;
		}

		Result["match_count"] = Resolved.Candidates.Num();
		if (Outcome == NeoPlaytestSel::EResolve::NotFound || Outcome == NeoPlaytestSel::EResolve::Ambiguous)
		{
			Result["status"] = Resolved.Candidates.IsEmpty() ? "actor_not_found" : "actor_ambiguous";
			Result["candidates"] = NeoPlaytestSel::MakeCandidatesTable(Lua, Resolved.Candidates);
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
				TEXT("Actor selector matched %d PIE actors; expected exactly one."),
				Resolved.Candidates.Num()));
			return Result;
		}

		AActor* Actor = Resolved.Actor;
		if (Outcome == NeoPlaytestSel::EResolve::ComponentNotFound || Outcome == NeoPlaytestSel::EResolve::ComponentAmbiguous)
		{
			Result["status"] = Resolved.ComponentCandidates.IsEmpty()
				? "component_not_found"
				: "component_ambiguous";
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
				TEXT("Component selector matched %d components on %s; expected exactly one."),
				Resolved.ComponentCandidates.Num(), *Actor->GetName()));
			Result["component_match_count"] = Resolved.ComponentCandidates.Num();
			Result["component_candidates"] = NeoPlaytestSel::MakeComponentCandidatesTable(Lua, Resolved.ComponentCandidates);
			return Result;
		}

		UActorComponent* SelectedComponent = Resolved.Component;
		UObject* PropertyTarget = SelectedComponent ? static_cast<UObject*>(SelectedComponent) : Actor;
		Result["world"] = NeoPlaytestSel::MakeWorldTable(Lua, *Resolved.Context, Resolved.World);
		Result["actor"] = NeoPlaytestSel::MakeActorTable(Lua, Actor);
		if (SelectedComponent)
		{
			Result["component"] = NeoPlaytestSel::MakeComponentTable(Lua, SelectedComponent);
		}

		sol::table Properties = Lua.create_table();
		sol::object PropertiesObj = Opts["properties"];
		if (PropertiesObj.valid() && PropertiesObj != sol::lua_nil)
		{
			if (!PropertiesObj.is<sol::table>())
			{
				Result["status"] = "invalid_request";
				Result["message"] = "properties must be an array of property names.";
				return Result;
			}

			sol::table RequestedProperties = PropertiesObj.as<sol::table>();
			for (size_t Index = 1; Index <= RequestedProperties.size(); ++Index)
			{
				sol::object NameObj = RequestedProperties[Index];
				if (!NameObj.valid() || !NameObj.is<std::string>())
				{
					Result["status"] = "invalid_request";
					Result["message"] = "properties must contain only property-name strings.";
					return Result;
				}

				const FString RequestedName = NeoLuaStr::ToFString(NameObj.as<std::string>());
				sol::table Entry;
				FString PropertyError;
				if (!NeoPlaytestSel::ReadNamedProperty(PropertyTarget, RequestedName, Lua, Entry, PropertyError))
				{
					Result["status"] = "property_not_found";
					Result["message"] = TCHAR_TO_UTF8(*PropertyError);
					Result["missing_property"] = TCHAR_TO_UTF8(*RequestedName);
					return Result;
				}
				Properties[TCHAR_TO_UTF8(*RequestedName)] = Entry;
			}
		}
		Result["properties"] = Properties;

		Result["ok"] = true;
		Result["status"] = "ok";
		FString TargetName = Actor->GetName();
		if (SelectedComponent)
		{
			TargetName += TEXT(".");
			TargetName += SelectedComponent->GetName();
		}
		Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
			TEXT("Read PIE state for %s."), *TargetName));
		return Result;
	}

	bool TryBuildRuntimePropertyInput(
		const sol::object& Value,
		NeoLuaProperty::FPropertyValueInput& OutInput,
		FString& OutError)
	{
		if (!Value.valid() || Value == sol::lua_nil)
		{
			OutError = TEXT("value is required and must be a string, boolean, or finite number.");
			return false;
		}
		if (Value.is<bool>())
		{
			OutInput.BoolValue = Value.as<bool>();
			OutInput.bIsBool = true;
			return true;
		}
		if (Value.is<int>())
		{
			OutInput.NumberValue = static_cast<double>(Value.as<int>());
			OutInput.bIsNumber = true;
			return true;
		}
		if (Value.is<double>())
		{
			const double Number = Value.as<double>();
			if (!FMath::IsFinite(Number))
			{
				OutError = TEXT("numeric value must be finite.");
				return false;
			}
			OutInput.NumberValue = Number;
			OutInput.bIsNumber = true;
			return true;
		}
		if (Value.is<std::string>())
		{
			OutInput.StringValue = NeoLuaStr::ToFString(Value.as<std::string>());
			OutInput.bIsString = true;
			return true;
		}

		OutError = TEXT("value must be a string, boolean, or finite number.");
		return false;
	}

	enum class ERuntimeSetterResult : uint8
	{
		NotFound,
		Invoked,
	};

	FString RuntimeSetterStem(const FString& Source)
	{
		FString Stem;
		Stem.Reserve(Source.Len());
		for (const TCHAR Character : Source)
		{
			if (FChar::IsAlnum(Character))
			{
				Stem.AppendChar(Character);
			}
		}
		return Stem;
	}

	ERuntimeSetterResult TryInvokeRuntimeSetter(
		UObject* Target,
		FProperty* Property,
		const NeoLuaProperty::FPropertyValueInput& Input,
		FString& OutSetter)
	{
		if (!Target || !Property)
		{
			return ERuntimeSetterResult::NotFound;
		}

		// Runtime engine properties frequently require a public setter to update
		// scene proxies, replication state, overlaps, or other derived state.
		// Discover that setter from reflection instead of a hand-maintained
		// property allowlist. BlueprintSetter is authoritative;
		// the display name covers engine properties such as bHidden whose public
		// API is SetActorHiddenInGame; conventional Set<Property> names cover
		// components such as ULightComponent::SetIntensity.
		TArray<FString> Candidates;
		const auto AddCandidate = [&Candidates](const FString& Candidate)
		{
			if (!Candidate.IsEmpty())
			{
				Candidates.AddUnique(Candidate);
			}
		};

		AddCandidate(Property->GetMetaData(TEXT("BlueprintSetter")));
		AddCandidate(TEXT("Set") + RuntimeSetterStem(
			Property->GetDisplayNameText().ToString()));
		AddCandidate(TEXT("Set") + Property->GetName());
		if (Property->GetName().Len() > 1
			&& Property->GetName()[0] == TEXT('b')
			&& FChar::IsUpper(Property->GetName()[1]))
		{
			AddCandidate(TEXT("Set") + Property->GetName().RightChop(1));
		}

		for (const FString& Candidate : Candidates)
		{
			UFunction* Function = Target->FindFunction(FName(*Candidate));
			if (!Function
				|| !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable)
				|| Function->HasAnyFunctionFlags(FUNC_Static)
				|| Function->HasMetaData(TEXT("Latent")))
			{
				continue;
			}

			FProperty* InputParameter = nullptr;
			bool bUnsupportedSignature = false;
			for (TFieldIterator<FProperty> It(Function); It; ++It)
			{
				FProperty* Parameter = *It;
				if (!Parameter->HasAnyPropertyFlags(CPF_Parm))
				{
					continue;
				}
				if (Parameter->HasAnyPropertyFlags(CPF_ReturnParm)
					|| (Parameter->HasAnyPropertyFlags(CPF_OutParm)
						&& !Parameter->HasAnyPropertyFlags(CPF_ConstParm))
					|| InputParameter)
				{
					bUnsupportedSignature = true;
					break;
				}
				InputParameter = Parameter;
			}
			if (bUnsupportedSignature || !InputParameter)
			{
				continue;
			}

			FStructOnScope Parameters(Function);
			void* ParameterValue =
				InputParameter->ContainerPtrToValuePtr<void>(
					Parameters.GetStructMemory());
			FString ParameterError;
			if (!NeoLuaProperty::SetPropertyValue(
					InputParameter,
					ParameterValue,
					nullptr,
					Input,
					ParameterError))
			{
				continue;
			}

			Target->ProcessEvent(Function, Parameters.GetStructMemory());
			OutSetter = Function->GetPathName();
			return ERuntimeSetterResult::Invoked;
		}

		return ERuntimeSetterResult::NotFound;
	}

	sol::table WritePlaytestState(const sol::table& Opts, sol::this_state S)
	{
		sol::state_view Lua(S);

		// Resolve through the exact same immutable PIE-instance, actor, label,
		// class, tag, and component contract as playtest_read_state. The
		// returned object paths uniquely identify the live PIE objects.
		sol::table Result = ReadPlaytestState(Opts, S);
		if (!Result.get_or("ok", false))
		{
			FString Message = NeoLuaStr::ToFString(
				Result.get_or<std::string>("message", ""));
			Message.ReplaceInline(
				TEXT("playtest_read_state"),
				TEXT("playtest_write_state"),
				ESearchCase::CaseSensitive);
			Result["message"] = TCHAR_TO_UTF8(*Message);
			return Result;
		}

		const FString PropertyName = NeoLuaStr::ToFString(
			Opts.get_or<std::string>("property", ""));
		if (PropertyName.IsEmpty())
		{
			Result["ok"] = false;
			Result["status"] = "invalid_request";
			Result["message"] = "playtest_write_state requires property.";
			return Result;
		}

		sol::object Value = Opts["value"];
		NeoLuaProperty::FPropertyValueInput Input;
		FString ValueError;
		if (!TryBuildRuntimePropertyInput(Value, Input, ValueError))
		{
			Result["ok"] = false;
			Result["status"] = "invalid_value";
			Result["message"] = TCHAR_TO_UTF8(*ValueError);
			return Result;
		}

		sol::table ActorInfo = Result["actor"];
		FString TargetPath = NeoLuaStr::ToFString(
			ActorInfo.get_or<std::string>("path", ""));
		sol::object ComponentObject = Result["component"];
		if (ComponentObject.valid()
			&& ComponentObject != sol::lua_nil
			&& ComponentObject.is<sol::table>())
		{
			sol::table ComponentInfo = ComponentObject.as<sol::table>();
			TargetPath = NeoLuaStr::ToFString(
				ComponentInfo.get_or<std::string>("path", ""));
		}

		UObject* Target = TargetPath.IsEmpty()
			? nullptr
			: StaticFindObject(UObject::StaticClass(), nullptr, *TargetPath);
		if (!IsValid(Target))
		{
			Result["ok"] = false;
			Result["status"] = "target_stale";
			Result["message"] =
				"The exact PIE target became invalid before the property write.";
			return Result;
		}

		FProperty* Property = Target->GetClass()->FindPropertyByName(
			FName(*PropertyName));
		if (!Property
			|| !Property->GetName().Equals(
				PropertyName, ESearchCase::CaseSensitive))
		{
			Result["ok"] = false;
			Result["status"] = "property_not_found";
			Result["missing_property"] = TCHAR_TO_UTF8(*PropertyName);
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
				TEXT("Property '%s' not found on %s."),
				*PropertyName,
				*Target->GetClass()->GetPathName()));
			return Result;
		}

		const FString Before = NeoStackToolUtils::GetPropertyValueAsString(
			Target, Property, Target);
		FString WriteError;
		FString SetterPath;
		const ERuntimeSetterResult SetterResult = TryInvokeRuntimeSetter(
			Target,
			Property,
			Input,
			SetterPath);
		if (SetterResult == ERuntimeSetterResult::NotFound
			&& !NeoLuaProperty::SetRuntimePropertyValue(
					Property,
					Property->ContainerPtrToValuePtr<void>(Target),
					Target,
					Input,
					WriteError))
		{
			Result["ok"] = false;
			Result["status"] = "write_failed";
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
				TEXT("Could not write property '%s' on %s: %s"),
				*PropertyName,
				*Target->GetClass()->GetPathName(),
				*WriteError));
			return Result;
		}

		const void* ValuePtr =
			Property->ContainerPtrToValuePtr<void>(Target);
		sol::table Written = Lua.create_table();
		Written["name"] = TCHAR_TO_UTF8(*PropertyName);
		Written["type"] = TCHAR_TO_UTF8(
			*NeoStackToolUtils::GetPropertyTypeName(Property));
		Written["previous_serialized"] = TCHAR_TO_UTF8(*Before);
		Written["value"] =
			NeoLuaProperty::ReadPropertyAsSol(Property, ValuePtr, Lua);
		Written["serialized"] = TCHAR_TO_UTF8(
			*NeoStackToolUtils::GetPropertyValueAsString(
				Target, Property, Target));
		Written["write_mode"] =
			SetterResult == ERuntimeSetterResult::Invoked
				? "runtime_setter"
				: "property";
		if (!SetterPath.IsEmpty())
		{
			Written["setter"] = TCHAR_TO_UTF8(*SetterPath);
		}
		Result["written"] = Written;
		Result["ok"] = true;
		Result["status"] = "ok";
		Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
			TEXT("Wrote PIE state for %s.%s."),
			*Target->GetPathName(),
			*PropertyName));
		return Result;
	}

	sol::table MakeStatusTable(sol::this_state S, bool bOk = true, const FString& Message = FString())
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();

		const bool bQueued = GUnrealEd && GUnrealEd->IsPlaySessionRequestQueued();
		const bool bPlaying = GUnrealEd && GUnrealEd->IsPlayingSessionInEditor();
		const bool bInProgress = GUnrealEd && GUnrealEd->IsPlaySessionInProgress();
		const bool bSimulating = GUnrealEd && GUnrealEd->IsSimulatingInEditor();
		const bool bEnding = GUnrealEd && GUnrealEd->ShouldEndPlayMap();
		UWorld* PIEWorld = GetPIEWorld();

		Result["ok"] = bOk;
		Result["message"] = TCHAR_TO_UTF8(*Message);
		Result["queued"] = bQueued;
		Result["playing"] = bPlaying;
		Result["in_progress"] = bInProgress;
		Result["simulating"] = bSimulating;
		Result["ending"] = bEnding;
		Result["mode"] = TCHAR_TO_UTF8(*GetPlaytestMode());
		Result["has_pie_world"] = PIEWorld != nullptr;
		Result["map"] = PIEWorld ? TCHAR_TO_UTF8(*PIEWorld->GetMapName()) : "";

		TArray<const FWorldContext*> PIEContexts;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::PIE && Context.World())
				{
					PIEContexts.Add(&Context);
				}
			}
		}
		PIEContexts.Sort([](const FWorldContext& Left, const FWorldContext& Right)
		{
			return Left.PIEInstance < Right.PIEInstance;
		});

		sol::table Instances = Lua.create_table();
		for (int32 Index = 0; Index < PIEContexts.Num(); ++Index)
		{
			const FWorldContext& Context = *PIEContexts[Index];
			UWorld* World = Context.World();
			sol::table Instance = Lua.create_table();
			Instance["pie_instance"] = Context.PIEInstance;
			Instance["map"] = TCHAR_TO_UTF8(*World->GetMapName());
			Instance["path"] = TCHAR_TO_UTF8(*World->GetPathName());
			Instance["net_mode"] = TCHAR_TO_UTF8(NetModeName(World->GetNetMode()));
			Instance["has_viewport"] =
				Context.GameViewport
				&& Context.GameViewport->GetGameViewport() != nullptr;
			Instance["is_primary"] = Context.bIsPrimaryPIEInstance;
			Instance["local_player_count"] =
				Context.GameViewport && GEngine
				? GEngine->GetNumGamePlayers(Context.GameViewport)
				: 0;
			Instances[Index + 1] = Instance;
		}
		Result["instances"] = Instances;
		Result["instance_count"] = PIEContexts.Num();

		return Result;
	}

	sol::table MakeActionTable(sol::this_state S, bool bOk, bool bConsumed, const FString& Message)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		Result["ok"] = bOk;
		Result["consumed"] = bConsumed;
		Result["message"] = TCHAR_TO_UTF8(*Message);
		Result["mode"] = TCHAR_TO_UTF8(*GetPlaytestMode());
		return Result;
	}

	sol::table MakeCheckTable(sol::this_state S, bool bOk, bool bPassed, const FString& Message)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		Result["ok"] = bOk;
		Result["passed"] = bPassed;
		Result["message"] = TCHAR_TO_UTF8(*Message);
		Result["mode"] = TCHAR_TO_UTF8(*GetPlaytestMode());
		return Result;
	}

	FPlaytestInputTarget GetInputTarget(const TOptional<int32>& PIEInstance)
	{
		FPlaytestInputTarget Target;
		FWorldContext* Context = ResolvePIEWorldContext(PIEInstance);
		Target.World = Context ? Context->World() : nullptr;
		Target.PIEInstance = Context ? Context->PIEInstance : INDEX_NONE;

		if (Context && Context->GameViewport)
		{
			Target.Viewport = Context->GameViewport->GetGameViewport();
			Target.Client = Context->GameViewport;
			Target.GameViewportClient = Context->GameViewport;
		}

		return Target;
	}

	bool RequireInputTarget(
		const TOptional<int32>& PIEInstance,
		FPlaytestInputTarget& OutTarget,
		FString& OutError)
	{
		if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
		{
			OutError = TEXT("No active Play In Editor session. Call playtest_start() first.");
			return false;
		}

		OutTarget = GetInputTarget(PIEInstance);
		if (PIEInstance.IsSet() && !OutTarget.World)
		{
			OutError = FString::Printf(
				TEXT("No active PIE world found for pie_instance %d."),
				PIEInstance.GetValue());
			return false;
		}
		if (!OutTarget.Viewport)
		{
			OutError = PIEInstance.IsSet()
				? FString::Printf(
					TEXT("PIE instance %d has no viewport for input."),
					PIEInstance.GetValue())
				: TEXT("No PIE viewport found for input.");
			return false;
		}

		if (!OutTarget.Client)
		{
			OutError = TEXT("PIE viewport has no input client.");
			return false;
		}

		return true;
	}

	void AddInputTargetIdentity(
		sol::table& Result,
		const FPlaytestInputTarget& Target)
	{
		if (Target.PIEInstance != INDEX_NONE)
		{
			Result["pie_instance"] = Target.PIEInstance;
		}
		if (Target.World)
		{
			Result["world"] = TCHAR_TO_UTF8(*Target.World->GetPathName());
			Result["net_mode"] =
				TCHAR_TO_UTF8(NetModeName(Target.World->GetNetMode()));
		}
	}

	FKey ParseInputKey(const FString& KeyName)
	{
		if (KeyName.Len() == 1)
		{
			const TCHAR Upper = FChar::ToUpper(KeyName[0]);
			if ((Upper >= TEXT('A') && Upper <= TEXT('Z')) || (Upper >= TEXT('0') && Upper <= TEXT('9')))
			{
				return FKey(FName(FString::Chr(Upper)));
			}
		}

		return FKey(FName(*KeyName));
	}

	bool ParseInputEvent(const FString& EventName, EInputEvent& OutEvent)
	{
		const FString Lower = EventName.ToLower();
		if (Lower == TEXT("pressed") || Lower == TEXT("press") || Lower == TEXT("down"))
		{
			OutEvent = IE_Pressed;
			return true;
		}
		if (Lower == TEXT("released") || Lower == TEXT("release") || Lower == TEXT("up"))
		{
			OutEvent = IE_Released;
			return true;
		}
		if (Lower == TEXT("repeat") || Lower == TEXT("repeated"))
		{
			OutEvent = IE_Repeat;
			return true;
		}
		if (Lower == TEXT("double_click") || Lower == TEXT("doubleclick"))
		{
			OutEvent = IE_DoubleClick;
			return true;
		}

		return false;
	}

	bool SendPlaytestKey(const FKey& Key, EInputEvent Event, float Amount, FPlaytestInputTarget& Target)
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		FInputKeyEventArgs Args = FInputKeyEventArgs::CreateSimulated(
			Key,
			Event,
			Amount,
			Key.IsAnalog() ? 1 : 0,
			IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
			false,
			Target.Viewport);

		return Target.Client->InputKey(Args);
#else
		// Pre-5.7: InputKey signature varies across 5.4/5.5/5.6 (FInputKeyEventArgs lacks
		// CreateSimulated; the older positional overload was removed in 5.6). Stub out
		// rather than try to match every minor-version signature.
		(void)Key; (void)Event; (void)Amount; (void)Target;
		return false;
#endif
	}

	bool SendPlaytestAxis(const FKey& Key, float Value, float DeltaTime, int32 NumSamples, FPlaytestInputTarget& Target)
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		FInputKeyEventArgs Args = FInputKeyEventArgs::CreateSimulated(
			Key,
			IE_Axis,
			Value,
			FMath::Max(1, NumSamples),
			IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
			false,
			Target.Viewport);
		Args.DeltaTime = FMath::Max(0.0f, DeltaTime);

		return Target.Client->InputAxis(Args);
#else
		// Pre-5.7: InputAxis signature varies (5.6 uses FInputKeyEventArgs sans
		// CreateSimulated; 5.4/5.5 took positional args). Stub out.
		(void)Key; (void)Value; (void)DeltaTime; (void)NumSamples; (void)Target;
		return false;
#endif
	}

	bool ReadViewportPixels(FViewport* Viewport, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight)
	{
		if (!Viewport)
		{
			return false;
		}

		FIntPoint Size = Viewport->GetRenderTargetTextureSizeXY();
		if (Size.X <= 0 || Size.Y <= 0)
		{
			Size = Viewport->GetSizeXY();
		}

		if (Size.X <= 0 || Size.Y <= 0)
		{
			return false;
		}

		const FIntRect CaptureRect(0, 0, Size.X, Size.Y);
		OutPixels.Reset();
		OutPixels.SetNumUninitialized(CaptureRect.Area());

		if (GetViewportScreenShot(Viewport, OutPixels, CaptureRect))
		{
			OutWidth = Size.X;
			OutHeight = Size.Y;
			return true;
		}

		if (Viewport->GetSceneHDREnabled())
		{
			TArray<FLinearColor> LinearPixels;
			LinearPixels.SetNumUninitialized(CaptureRect.Area());
			if (GetViewportScreenShotHDR(Viewport, LinearPixels, CaptureRect))
			{
				OutPixels.SetNumUninitialized(LinearPixels.Num());
				ConvertFLinearColorsToFColorSRGB(LinearPixels.GetData(), OutPixels.GetData(), LinearPixels.Num());
				OutWidth = Size.X;
				OutHeight = Size.Y;
				return true;
			}
		}

		return false;
	}

	bool ReadPlayerViewPixels(
		UGameViewportClient* GameViewportClient,
		TArray<FColor>& OutPixels,
		int32& OutWidth,
		int32& OutHeight)
	{
		if (!GameViewportClient || !FSlateApplication::IsInitialized())
		{
			return false;
		}

		const TSharedPtr<SViewport> ViewportWidget =
			GameViewportClient->GetGameViewportWidget();
		if (!ViewportWidget.IsValid())
		{
			return false;
		}

		FIntVector Size(0, 0, 0);
		OutPixels.Reset();
		if (!FSlateApplication::Get().TakeScreenshot(
			ViewportWidget.ToSharedRef(), OutPixels, Size))
		{
			return false;
		}

		OutWidth = Size.X;
		OutHeight = Size.Y;
		const int32 RequiredPixelCount = OutWidth * OutHeight;
		if (OutWidth <= 0 || OutHeight <= 0 || OutPixels.Num() < RequiredPixelCount)
		{
			return false;
		}
		if (OutPixels.Num() > RequiredPixelCount)
		{
			OutPixels.SetNum(RequiredPixelCount);
		}
		return true;
	}

	bool GetOutputLogPath(FString& OutPath, int64& OutFileSize, FString& OutError)
	{
		OutPath = FPlatformOutputDevices::GetAbsoluteLogFilename();
		OutPath.TrimStartAndEndInline();
		if (OutPath.IsEmpty())
		{
			OutError = TEXT("Unreal did not report an active output log filename.");
			return false;
		}

		OutPath = FPaths::ConvertRelativePathToFull(OutPath);
		FPaths::NormalizeFilename(OutPath);

		IFileManager& FileManager = IFileManager::Get();
		if (!FileManager.FileExists(*OutPath))
		{
			OutError = FString::Printf(
				TEXT("Active output log file does not exist: %s"),
				*OutPath);
			return false;
		}

		OutFileSize = FileManager.FileSize(*OutPath);
		if (OutFileSize < 0)
		{
			OutError = FString::Printf(
				TEXT("Could not determine active output log size: %s"),
				*OutPath);
			return false;
		}

		return true;
	}

	bool ReadOutputLogLines(TArray<FString>& OutLines, FString& OutPath, FString& OutError)
	{
		if (GLog)
		{
			GLog->Flush();
		}

		int64 FileSize = INDEX_NONE;
		if (!GetOutputLogPath(OutPath, FileSize, OutError))
		{
			return false;
		}

		if (FileSize > 100 * 1024 * 1024)
		{
			OutError = FString::Printf(
				TEXT("Active output log exceeds 100MB, too large to read: %s"),
				*OutPath);
			return false;
		}

		TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*OutPath, FILEREAD_AllowWrite));
		if (!Reader)
		{
			OutError = FString::Printf(
				TEXT("Could not open active output log file for shared read: %s"),
				*OutPath);
			return false;
		}

		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(static_cast<int32>(FileSize));
		if (Bytes.Num() > 0)
		{
			Reader->Serialize(Bytes.GetData(), Bytes.Num());
			if (Reader->IsError())
			{
				OutError = FString::Printf(
					TEXT("Could not read active output log file: %s"),
					*OutPath);
				return false;
			}
		}

		FString Contents;
		FFileHelper::BufferToString(Contents, Bytes.GetData(), Bytes.Num());
		Contents.ParseIntoArrayLines(OutLines, false);
		return true;
	}

	bool TryGetLineFromMarker(const sol::object& SinceObj, int32& OutLine)
	{
		OutLine = 0;
		if (!SinceObj.valid() || SinceObj == sol::lua_nil)
		{
			return false;
		}

		if (SinceObj.is<int>())
		{
			OutLine = FMath::Max(0, SinceObj.as<int>());
			return true;
		}

		if (SinceObj.is<double>())
		{
			OutLine = FMath::Max(0, static_cast<int32>(SinceObj.as<double>()));
			return true;
		}

		if (SinceObj.is<sol::table>())
		{
			sol::table Marker = SinceObj.as<sol::table>();
			OutLine = FMath::Max(0, Marker.get_or("line", Marker.get_or("total_lines", 0)));
			return true;
		}

		return false;
	}

	sol::table MakeLogMarker(sol::this_state S)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();

		TArray<FString> Lines;
		FString Path;
		FString Error;
		if (!ReadOutputLogLines(Lines, Path, Error))
		{
			Result["ok"] = false;
			Result["message"] = TCHAR_TO_UTF8(*Error);
			Result["line"] = 0;
			Result["total_lines"] = 0;
			return Result;
		}

		Result["ok"] = true;
		Result["message"] = "Log marker captured.";
		Result["line"] = Lines.Num();
		Result["total_lines"] = Lines.Num();
		Result["path"] = TCHAR_TO_UTF8(*Path);
		return Result;
	}

	sol::table FindLogText(sol::this_state S, const FString& Needle, sol::optional<sol::table> OptsOpt)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();

		if (Needle.IsEmpty())
		{
			Result["ok"] = false;
			Result["found"] = false;
			Result["message"] = "playtest_log_contains requires non-empty text.";
			return Result;
		}

		int32 SinceLine = 0;
		bool bCaseSensitive = false;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			bCaseSensitive = Opts.get_or("case_sensitive", false);
			sol::object SinceObj = Opts["since"];
			TryGetLineFromMarker(SinceObj, SinceLine);
		}

		TArray<FString> Lines;
		FString Path;
		FString Error;
		if (!ReadOutputLogLines(Lines, Path, Error))
		{
			Result["ok"] = false;
			Result["found"] = false;
			Result["message"] = TCHAR_TO_UTF8(*Error);
			return Result;
		}

		const ESearchCase::Type SearchCase = bCaseSensitive ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;
		for (int32 Index = FMath::Clamp(SinceLine, 0, Lines.Num()); Index < Lines.Num(); ++Index)
		{
			if (Lines[Index].Contains(Needle, SearchCase))
			{
				Result["ok"] = true;
				Result["found"] = true;
				Result["message"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("Found log text: %s"), *Needle));
				Result["line"] = Index + 1;
				Result["total_lines"] = Lines.Num();
				Result["path"] = TCHAR_TO_UTF8(*Path);
				Result["text"] = TCHAR_TO_UTF8(*Lines[Index]);
				return Result;
			}
		}

		Result["ok"] = true;
		Result["found"] = false;
		Result["message"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("Log text not found: %s"), *Needle));
		Result["line"] = 0;
		Result["total_lines"] = Lines.Num();
		Result["path"] = TCHAR_TO_UTF8(*Path);
		return Result;
	}

	FToolResult EncodeViewportCapture(
		TArray<FColor>& Pixels,
		int32 Width,
		int32 Height,
		int32 MaxDimension,
		const FString& Message)
	{
		if (Pixels.Num() != Width * Height || Width <= 0 || Height <= 0)
		{
			return FToolResult::Fail(TEXT("Invalid PIE viewport pixel data"));
		}

		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255;
		}

		int32 OutWidth = Width;
		int32 OutHeight = Height;
		TArray<FColor>* PixelsToEncode = &Pixels;
		TArray<FColor> DownscaledPixels;

		const int32 MaxDim = FMath::Max(Width, Height);
		if (MaxDim > MaxDimension)
		{
			const float Scale = static_cast<float>(MaxDimension) / static_cast<float>(MaxDim);
			OutWidth = FMath::Max(1, static_cast<int32>(Width * Scale));
			OutHeight = FMath::Max(1, static_cast<int32>(Height * Scale));
			DownscaledPixels.SetNum(OutWidth * OutHeight);

			for (int32 Y = 0; Y < OutHeight; ++Y)
			{
				for (int32 X = 0; X < OutWidth; ++X)
				{
					const int32 SrcX = FMath::Min(static_cast<int32>(X / Scale), Width - 1);
					const int32 SrcY = FMath::Min(static_cast<int32>(Y / Scale), Height - 1);
					DownscaledPixels[Y * OutWidth + X] = Pixels[SrcY * Width + SrcX];
				}
			}

			PixelsToEncode = &DownscaledPixels;
		}

		TArray64<uint8> PNGData;
		FImageUtils::PNGCompressImageArray(OutWidth, OutHeight, TArrayView64<const FColor>(*PixelsToEncode), PNGData);
		if (PNGData.Num() == 0)
		{
			return FToolResult::Fail(TEXT("Failed to encode PIE viewport screenshot"));
		}

		const uint32 PNGSize = static_cast<uint32>(FMath::Min(PNGData.Num(), static_cast<int64>(MAX_uint32)));
		const FString Base64 = FBase64::Encode(PNGData.GetData(), PNGSize);
		const FString FullMessage = FString::Printf(
			TEXT("%s (%dx%d)"), *Message, OutWidth, OutHeight);
		return FToolResult::OkWithImage(FullMessage, Base64, TEXT("image/png"), OutWidth, OutHeight);
	}

	FToolResult CapturePIEViewport(
		int32 MaxDimension,
		EPlaytestCaptureMode CaptureMode,
		const TOptional<int32>& PIEInstance = TOptional<int32>())
	{
		if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
		{
			return FToolResult::Fail(TEXT("No active Play In Editor session. Call playtest_start() first."));
		}
		if (GUnrealEd->ShouldEndPlayMap())
		{
			return FToolResult::Fail(TEXT(
				"The Play In Editor session is ending; viewport capture was skipped."));
		}

		const FPlaytestInputTarget Target = GetInputTarget(PIEInstance);
		if (PIEInstance.IsSet() && !Target.World)
		{
			return FToolResult::Fail(FString::Printf(
				TEXT("No active PIE world found for pie_instance %d."),
				PIEInstance.GetValue()));
		}

		FViewport* Viewport = Target.Viewport;
		if (!Viewport || !Target.World || Target.World->bIsTearingDown)
		{
			return FToolResult::Fail(
				PIEInstance.IsSet()
					? FString::Printf(
						TEXT("PIE instance %d has no viewport for observation."),
						PIEInstance.GetValue())
					: TEXT("No PIE viewport found for observation."));
		}
		if (!Target.GameViewportClient
			|| !Target.GameViewportClient->GetGameViewportWidget().IsValid())
		{
			return FToolResult::Fail(TEXT(
				"The PIE viewport is no longer available for observation."));
		}

		FScopedConditionalWorldSwitcher WorldSwitcher(Target.World);
		TArray<FColor> Pixels;
		int32 Width = 0;
		int32 Height = 0;
		FString CaptureDescription;
		if (CaptureMode == EPlaytestCaptureMode::PlayerView)
		{
			if (!Target.GameViewportClient)
			{
				return FToolResult::Fail(TEXT(
					"The selected PIE instance has no game viewport client for capture_mode='player_view'."));
			}
			if (!FSlateApplication::IsInitialized())
			{
				return FToolResult::Fail(TEXT(
					"Slate is unavailable for capture_mode='player_view'. No scene-only fallback was used."));
			}
			if (!Target.GameViewportClient->GetGameViewportWidget().IsValid())
			{
				return FToolResult::Fail(TEXT(
					"The selected PIE instance has no composed Slate viewport for capture_mode='player_view'. No scene-only fallback was used."));
			}
			if (!ReadPlayerViewPixels(
				Target.GameViewportClient, Pixels, Width, Height))
			{
				return FToolResult::Fail(TEXT(
					"Failed to capture the composed PIE player view (includes_ui=true). No scene-only fallback was used."));
			}
			CaptureDescription = TEXT(
				"PIE player_view screenshot (capture_mode=player_view, includes_ui=true)");
		}
		else
		{
			if (GUnrealEd->ShouldEndPlayMap() || Target.World->bIsTearingDown)
			{
				return FToolResult::Fail(TEXT(
					"The Play In Editor session is ending; viewport draw was skipped."));
			}
			Viewport->Draw();
			FlushRenderingCommands();
			if (!ReadViewportPixels(Viewport, Pixels, Width, Height))
			{
				return FToolResult::Fail(TEXT("Failed to read pixels from PIE viewport."));
			}
			CaptureDescription = TEXT(
				"PIE scene screenshot (capture_mode=scene, includes_ui=false)");
		}

		if (PIEInstance.IsSet())
		{
			CaptureDescription = FString::Printf(
				TEXT("PIE instance %d %s"),
				PIEInstance.GetValue(),
				*CaptureDescription.RightChop(4));
		}

		FToolResult Result = EncodeViewportCapture(
			Pixels, Width, Height, MaxDimension, CaptureDescription);
		return Result;
	}

	sol::table CaptureScreenshotMarker(
		sol::this_state S,
		sol::optional<sol::table> OptsOpt = sol::nullopt)
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();

		if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
		{
			Result["ok"] = false;
			Result["message"] = "No active Play In Editor session. Call playtest_start() first.";
			return Result;
		}
		if (GUnrealEd->ShouldEndPlayMap())
		{
			Result["ok"] = false;
			Result["message"] = "The Play In Editor session is ending; screenshot marker was skipped.";
			return Result;
		}

		TOptional<int32> PIEInstance;
		if (OptsOpt.has_value())
		{
			FString Error;
			if (!TryReadPIEInstance(OptsOpt.value(), PIEInstance, Error))
			{
				Result["ok"] = false;
				Result["message"] = TCHAR_TO_UTF8(*Error);
				return Result;
			}
		}

		const FPlaytestInputTarget Target = GetInputTarget(PIEInstance);
		if (PIEInstance.IsSet() && !Target.World)
		{
			Result["ok"] = false;
			Result["message"] = TCHAR_TO_UTF8(*FString::Printf(
				TEXT("No active PIE world found for pie_instance %d."),
				PIEInstance.GetValue()));
			return Result;
		}

		FViewport* Viewport = Target.Viewport;
		if (!Viewport || !Target.World || Target.World->bIsTearingDown)
		{
			Result["ok"] = false;
			Result["message"] = PIEInstance.IsSet()
				? TCHAR_TO_UTF8(*FString::Printf(
					TEXT("PIE instance %d has no viewport for screenshot marker."),
					PIEInstance.GetValue()))
				: "No PIE viewport found for screenshot marker.";
			return Result;
		}
		if (!Target.GameViewportClient
			|| !Target.GameViewportClient->GetGameViewportWidget().IsValid())
		{
			Result["ok"] = false;
			Result["message"] = "The PIE viewport is no longer available for a screenshot marker.";
			return Result;
		}

		FScopedConditionalWorldSwitcher WorldSwitcher(Target.World);
		if (GUnrealEd->ShouldEndPlayMap() || Target.World->bIsTearingDown)
		{
			Result["ok"] = false;
			Result["message"] = "The Play In Editor session is ending; viewport draw was skipped.";
			return Result;
		}
		Viewport->Draw();
		FlushRenderingCommands();

		TArray<FColor> Pixels;
		int32 Width = 0;
		int32 Height = 0;
		if (!ReadViewportPixels(Viewport, Pixels, Width, Height))
		{
			Result["ok"] = false;
			Result["message"] = "Failed to read pixels from PIE viewport.";
			return Result;
		}

		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255;
		}

		const int32 PixelBytes = static_cast<int32>(Pixels.Num() * sizeof(FColor));
		const uint32 Hash = FCrc::MemCrc32(Pixels.GetData(), PixelBytes);
		Result["ok"] = true;
		Result["message"] = "Screenshot marker captured.";
		Result["width"] = Width;
		Result["height"] = Height;
		Result["hash"] = TCHAR_TO_UTF8(*FString::Printf(TEXT("%08x"), Hash));
		Result["pixel_count"] = Pixels.Num();
		if (Target.PIEInstance != INDEX_NONE)
		{
			Result["pie_instance"] = Target.PIEInstance;
		}
		return Result;
	}

	bool TryGetScreenshotHash(const sol::object& Obj, FString& OutHash, FString& OutError)
	{
		if (!Obj.valid() || Obj == sol::lua_nil || !Obj.is<sol::table>())
		{
			OutError = TEXT("Expected a screenshot marker table.");
			return false;
		}

		sol::table Marker = Obj.as<sol::table>();
		if (!Marker.get_or("ok", false))
		{
			OutError = NeoLuaStr::ToFString(Marker.get_or<std::string>("message", "Screenshot marker is not ok."));
			return false;
		}

		OutHash = NeoLuaStr::ToFString(Marker.get_or<std::string>("hash", ""));
		if (OutHash.IsEmpty())
		{
			OutError = TEXT("Screenshot marker has no hash.");
			return false;
		}

		return true;
	}

	void SessionLog(const TWeakPtr<FNeoLuaState>& WeakRunner, const FString& Msg)
	{
		if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
		{
			if (FLuaSessionData* S = Runner->GetSession())
			{
				S->Log(Msg);
			}
		}
	}

	void SessionAddImages(const TWeakPtr<FNeoLuaState>& WeakRunner, const TArray<FToolResultImage>& Images)
	{
		if (TSharedPtr<FNeoLuaState> Runner = WeakRunner.Pin())
		{
			if (FLuaSessionData* S = Runner->GetSession())
			{
				S->AddImages(Images);
			}
		}
	}

	int PlaytestWaitLuaCFunc(lua_State* L)
	{
		float Seconds = 0.0f;
		if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
		{
			Seconds = static_cast<float>(lua_tonumber(L, 1));
		}
		Seconds = FMath::Clamp(Seconds, 0.0f, 120.0f);

		return UE::NeoStack::Lua::AwaitAsync(L,
			[Seconds](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));

				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([SharedContinuation](float) -> bool
					{
						(*SharedContinuation)([](lua_State* CoroL) -> int
						{
							lua_pushboolean(CoroL, 1);
							return 1;
						});
						return false;
					}),
					Seconds);
			});
	}

	int PlaytestWaitFramesLuaCFunc(lua_State* L)
	{
		int32 Frames = 1;
		if (lua_gettop(L) >= 1 && lua_isnumber(L, 1))
		{
			Frames = static_cast<int32>(lua_tointeger(L, 1));
		}
		Frames = FMath::Clamp(Frames, 1, MaxWaitFrames);

		return UE::NeoStack::Lua::AwaitAsync(L,
			[Frames](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));
				const TSharedRef<int32> RemainingFrames = MakeShared<int32>(Frames);

				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([SharedContinuation, RemainingFrames, Frames](float) -> bool
					{
						--(*RemainingFrames);
						if (*RemainingFrames > 0)
						{
							return true;
						}

						(*SharedContinuation)([Frames](lua_State* CoroL) -> int
						{
							lua_newtable(CoroL);
							lua_pushboolean(CoroL, 1);
							lua_setfield(CoroL, -2, "ok");
							lua_pushinteger(CoroL, Frames);
							lua_setfield(CoroL, -2, "frames");
							lua_pushliteral(CoroL, "Frame wait complete.");
							lua_setfield(CoroL, -2, "message");
							return 1;
						});
						return false;
					}),
					0.0f);
			});
	}

	struct FLateJoinCandidate
	{
		int32 PIEInstance = INDEX_NONE;
		int32 InstanceCount = 0;
		FString Map;
		ENetMode NetMode = NM_MAX;
		bool bHasViewport = false;
		bool bHasBegunPlay = false;
		bool bHasPlayerController = false;
		bool bConnected = false;
	};

	TSet<int32> GetActivePIEInstanceIds()
	{
		TSet<int32> InstanceIds;
		if (!GEngine)
		{
			return InstanceIds;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE && Context.World())
			{
				InstanceIds.Add(Context.PIEInstance);
			}
		}
		return InstanceIds;
	}

	bool ValidateLateJoinSession(
		TSet<int32>& OutInstanceIds,
		FString& OutError,
		bool bRequireCapacity = true)
	{
		OutInstanceIds = GetActivePIEInstanceIds();
		if (!GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
		{
			OutError = TEXT("No active Play In Editor session. Call playtest_start() first.");
			return false;
		}
		if (GUnrealEd->IsSimulatingInEditor())
		{
			OutError = TEXT("Late join is not supported in Simulate In Editor mode.");
			return false;
		}
		if (GUnrealEd->ShouldEndPlayMap())
		{
			OutError = TEXT("The active Play In Editor session is ending.");
			return false;
		}
		if (!GEditor || !GEditor->bAllowMultiplePIEWorlds)
		{
			OutError = TEXT("This editor does not allow multiple in-process PIE worlds.");
			return false;
		}
		if (OutInstanceIds.IsEmpty())
		{
			OutError = TEXT("The active Play In Editor session has no ready PIE worlds.");
			return false;
		}
		if (bRequireCapacity && OutInstanceIds.Num() >= MaxPIEInstances)
		{
			OutError = FString::Printf(
				TEXT("Late join is limited to %d in-process PIE instances."),
				MaxPIEInstances);
			return false;
		}

		bool bHasNetworkServer = false;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType != EWorldType::PIE || !World)
			{
				continue;
			}

			const ENetMode NetMode = World->GetNetMode();
			bHasNetworkServer |=
				NetMode == NM_ListenServer || NetMode == NM_DedicatedServer;
		}
		if (!bHasNetworkServer)
		{
			OutError = TEXT(
				"Late join requires an active listen-server or dedicated-server PIE session.");
			return false;
		}
		return true;
	}

	bool FindLateJoinCandidate(
		const TSet<int32>& BeforeInstanceIds,
		FLateJoinCandidate& OutCandidate,
		int32& OutNewInstanceCount)
	{
		OutCandidate = FLateJoinCandidate{};
		OutNewInstanceCount = 0;
		if (!GEngine)
		{
			return false;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType != EWorldType::PIE || !World)
			{
				continue;
			}

			++OutCandidate.InstanceCount;
			if (BeforeInstanceIds.Contains(Context.PIEInstance))
			{
				continue;
			}

			++OutNewInstanceCount;
			OutCandidate.PIEInstance = Context.PIEInstance;
			OutCandidate.Map = World->GetMapName();
			OutCandidate.NetMode = World->GetNetMode();
			OutCandidate.bHasViewport =
				Context.GameViewport
				&& Context.GameViewport->GetGameViewport() != nullptr;
			OutCandidate.bHasBegunPlay = World->HasBegunPlay();
			OutCandidate.bHasPlayerController =
				World->GetFirstPlayerController() != nullptr;

			UNetDriver* NetDriver = World->GetNetDriver();
			UNetConnection* ServerConnection =
				NetDriver ? NetDriver->ServerConnection : nullptr;
			OutCandidate.bConnected =
				ServerConnection
				&& ServerConnection->GetConnectionState() == USOCK_Open;
		}
		return OutNewInstanceCount == 1;
	}

	int PushLateJoinResult(
		lua_State* L,
		bool bOk,
		const FString& Status,
		const FString& Message,
		bool bRequested,
		int32 BeforeCount,
		const FLateJoinCandidate& Candidate)
	{
		lua_newtable(L);
		lua_pushboolean(L, bOk);
		lua_setfield(L, -2, "ok");
		lua_pushstring(L, TCHAR_TO_UTF8(*Status));
		lua_setfield(L, -2, "status");
		lua_pushstring(L, TCHAR_TO_UTF8(*Message));
		lua_setfield(L, -2, "message");
		lua_pushboolean(L, bRequested);
		lua_setfield(L, -2, "requested");
		lua_pushinteger(L, BeforeCount);
		lua_setfield(L, -2, "before_count");
		lua_pushinteger(L, Candidate.InstanceCount);
		lua_setfield(L, -2, "instance_count");
		if (Candidate.PIEInstance != INDEX_NONE)
		{
			lua_pushinteger(L, Candidate.PIEInstance);
			lua_setfield(L, -2, "pie_instance");
			lua_pushstring(L, TCHAR_TO_UTF8(*Candidate.Map));
			lua_setfield(L, -2, "map");
			lua_pushstring(L, TCHAR_TO_UTF8(NetModeName(Candidate.NetMode)));
			lua_setfield(L, -2, "net_mode");
			lua_pushboolean(L, Candidate.bHasViewport);
			lua_setfield(L, -2, "has_viewport");
			lua_pushboolean(L, Candidate.bHasBegunPlay);
			lua_setfield(L, -2, "has_begun_play");
			lua_pushboolean(L, Candidate.bHasPlayerController);
			lua_setfield(L, -2, "has_player_controller");
			lua_pushboolean(L, Candidate.bConnected);
			lua_setfield(L, -2, "connected");
		}
		return 1;
	}

	int PlaytestAddClientLuaCFunc(lua_State* L)
	{
		double TimeoutSeconds = DefaultLateJoinTimeoutSeconds;
		if (lua_gettop(L) >= 1 && !lua_isnil(L, 1))
		{
			if (!lua_istable(L, 1))
			{
				FLateJoinCandidate Empty;
				Empty.InstanceCount = GetActivePIEInstanceIds().Num();
				return PushLateJoinResult(
					L, false, TEXT("invalid_options"),
					TEXT("playtest_add_client opts must be a table."),
					false, Empty.InstanceCount, Empty);
			}

			lua_getfield(L, 1, "timeout");
			if (!lua_isnil(L, -1))
			{
				if (!lua_isnumber(L, -1))
				{
					lua_pop(L, 1);
					FLateJoinCandidate Empty;
					Empty.InstanceCount = GetActivePIEInstanceIds().Num();
					return PushLateJoinResult(
						L, false, TEXT("invalid_options"),
						TEXT("timeout must be a number between 0.1 and 120 seconds."),
						false, Empty.InstanceCount, Empty);
				}
				TimeoutSeconds = lua_tonumber(L, -1);
			}
			lua_pop(L, 1);
			if (!FMath::IsFinite(TimeoutSeconds)
				|| TimeoutSeconds < 0.1
				|| TimeoutSeconds > MaxLateJoinTimeoutSeconds)
			{
				FLateJoinCandidate Empty;
				Empty.InstanceCount = GetActivePIEInstanceIds().Num();
				return PushLateJoinResult(
					L, false, TEXT("invalid_options"),
					TEXT("timeout must be a finite number between 0.1 and 120 seconds."),
					false, Empty.InstanceCount, Empty);
			}
		}

		TSet<int32> BeforeInstanceIds;
		FString ValidationError;
		if (!ValidateLateJoinSession(BeforeInstanceIds, ValidationError))
		{
			FLateJoinCandidate Empty;
			Empty.InstanceCount = BeforeInstanceIds.Num();
			return PushLateJoinResult(
				L, false, TEXT("invalid_session"), ValidationError,
				false, BeforeInstanceIds.Num(), Empty);
		}
		if (GLateJoinRequestInFlight)
		{
			FLateJoinCandidate Empty;
			Empty.InstanceCount = BeforeInstanceIds.Num();
			return PushLateJoinResult(
				L, false, TEXT("request_in_flight"),
				TEXT("A NeoStack late-join request is already in flight."),
				false, BeforeInstanceIds.Num(), Empty);
		}

		const int32 BeforeCount = BeforeInstanceIds.Num();
		TWeakPtr<FNeoLuaState> WeakRunner = FNeoLuaState::FindForState(L);
		return UE::NeoStack::Lua::AwaitAsync(L,
			[BeforeInstanceIds = MoveTemp(BeforeInstanceIds), BeforeCount,
			 TimeoutSeconds, WeakRunner](
				UE::NeoStack::Lua::FAwaitContinuation Continuation) mutable
			{
				GLateJoinRequestInFlight = true;
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation>
					SharedContinuation =
						MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(
							MoveTemp(Continuation));
				const TSharedRef<TSet<int32>> SharedBeforeIds =
					MakeShared<TSet<int32>>(MoveTemp(BeforeInstanceIds));
				const TSharedRef<bool> RequestIssued = MakeShared<bool>(false);
				const TSharedRef<int32> StableTicks = MakeShared<int32>(0);
				const TSharedRef<int32> StablePIEInstance =
					MakeShared<int32>(INDEX_NONE);
				const double StartedAt = FPlatformTime::Seconds();

				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda(
						[SharedContinuation, SharedBeforeIds, RequestIssued,
						 StableTicks, StablePIEInstance, BeforeCount,
						 TimeoutSeconds, StartedAt, WeakRunner](float) -> bool
						{
							auto Finish =
								[&](bool bOk, const FString& Status,
									const FString& Message, bool bRequested,
									const FLateJoinCandidate& Candidate) -> bool
								{
									GLateJoinRequestInFlight = false;
									SessionLog(WeakRunner, FString::Printf(
										TEXT("[%s] playtest_add_client -> %s"),
										bOk ? TEXT("OK") : TEXT("ERROR"),
										*Message));
									(*SharedContinuation)(
										[bOk, Status, Message, bRequested,
										 BeforeCount, Candidate](lua_State* CoroL) -> int
										{
											return PushLateJoinResult(
												CoroL, bOk, Status, Message,
												bRequested, BeforeCount, Candidate);
										});
									return false;
								};

							TSet<int32> CurrentIds;
							FString SessionError;
			if (!ValidateLateJoinSession(CurrentIds, SessionError, false))
							{
								FLateJoinCandidate Empty;
								Empty.InstanceCount = CurrentIds.Num();
								return Finish(
									false, TEXT("session_ended"), SessionError,
									*RequestIssued, Empty);
							}

							if (!*RequestIssued)
							{
								GUnrealEd->RequestLateJoin();
								*RequestIssued = true;
								return true;
							}

							FLateJoinCandidate Candidate;
							int32 NewInstanceCount = 0;
							const bool bFoundOne = FindLateJoinCandidate(
								*SharedBeforeIds, Candidate, NewInstanceCount);
							if (NewInstanceCount > 1)
							{
								return Finish(
									false, TEXT("unexpected_instance_count"),
									TEXT("Late join created more than one new PIE instance."),
									true, Candidate);
							}

							const bool bReady =
								bFoundOne
								&& Candidate.NetMode == NM_Client
								&& Candidate.bHasViewport
								&& Candidate.bHasBegunPlay
								&& Candidate.bHasPlayerController
								&& Candidate.bConnected;
							if (bReady)
							{
								if (*StablePIEInstance == Candidate.PIEInstance)
								{
									++(*StableTicks);
								}
								else
								{
									*StablePIEInstance = Candidate.PIEInstance;
									*StableTicks = 1;
								}
								if (*StableTicks >= 2)
								{
									return Finish(
										true, TEXT("joined"),
										FString::Printf(
											TEXT("PIE client %d joined and connected."),
											Candidate.PIEInstance),
										true, Candidate);
								}
							}
							else
							{
								*StableTicks = 0;
								*StablePIEInstance = INDEX_NONE;
							}

							if (FPlatformTime::Seconds() - StartedAt
								>= TimeoutSeconds)
							{
								return Finish(
									false, TEXT("timeout"),
									TEXT("Timed out waiting for one connected late-join PIE client."),
									true, Candidate);
							}
							return true;
						}),
					0.0f);
			});
	}

	int PlaytestObserveLuaCFunc(lua_State* L)
	{
		int32 MaxDimension = DefaultObserveMaxDimension;
		int32 WaitForReadyMs = DefaultObserveWaitMs;
		EPlaytestCaptureMode CaptureMode = EPlaytestCaptureMode::Scene;
		TOptional<int32> PIEInstance;

		if (lua_gettop(L) >= 1 && lua_istable(L, 1))
		{
			sol::table T(L, 1);
			MaxDimension = FMath::Clamp(static_cast<int32>(T.get_or("max_dimension", DefaultObserveMaxDimension)), 64, MaxObserveDimension);
			WaitForReadyMs = FMath::Clamp(static_cast<int32>(T.get_or("wait_for_ready_ms", DefaultObserveWaitMs)), 0, MaxObserveWaitMs);
			FString Error;
			if (!TryReadCaptureMode(T, CaptureMode, Error)
				|| !TryReadPIEInstance(T, PIEInstance, Error))
			{
				lua_pushstring(L, TCHAR_TO_UTF8(*Error));
				return 1;
			}
		}

		TWeakPtr<FNeoLuaState> WeakRunner = FNeoLuaState::FindForState(L);

		return UE::NeoStack::Lua::AwaitAsync(L,
			[MaxDimension, WaitForReadyMs, CaptureMode, PIEInstance, WeakRunner](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				const TSharedRef<UE::NeoStack::Lua::FAwaitContinuation> SharedContinuation =
					MakeShared<UE::NeoStack::Lua::FAwaitContinuation>(MoveTemp(Continuation));

				FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([MaxDimension, CaptureMode, PIEInstance, WeakRunner, SharedContinuation](float) -> bool
					{
						const FToolResult Result = CapturePIEViewport(
							MaxDimension, CaptureMode, PIEInstance);
						SessionAddImages(WeakRunner, Result.Images);
						SessionLog(WeakRunner, Result.Output);

						const FString Output = Result.Output;
						(*SharedContinuation)([Output](lua_State* CoroL) -> int
						{
							lua_pushstring(CoroL, TCHAR_TO_UTF8(*Output));
							return 1;
						});
						return false;
					}),
					static_cast<float>(WaitForReadyMs) / 1000.0f);
			});
	}
}

static TArray<FLuaFunctionDoc> PlaytestDocs = {
	{ TEXT("playtest_preflight()"), TEXT("Read active-world UE 5.8 Nanite/SM6 PIE crash preflight. Unloaded compiled terrain sections are counted but never treated as proof of Nanite. This does not certify all rendering settings."), TEXT("table") },
	{ TEXT("playtest_start(opts?)"),
	  TEXT("Start an in-process PIE/SIE session. opts: {mode='pie'|'simulate', map='/Game/Maps/Map', clients=1..10, network_mode='standalone'|'listen_server'|'client', run_under_one_process=true, server_port=1..65535, use_new_window=false}. use_new_window puts every client in its own floating game window instead of the level-editor viewport. Multiplayer options are PIE-only and read back before the request."),
	  TEXT("table") },
	{ TEXT("playtest_stop()"),
	  TEXT("Cancel a queued play request or request the active PIE/SIE session to end. Returns status table."),
	  TEXT("table") },
	{ TEXT("playtest_add_client(opts?)"),
	  TEXT("Add one connected client to an active in-process networked PIE session through Unreal's deferred late-join path. Requires a listen/dedicated server and refuses SIE. opts: {timeout=30.0}. Returns exact new pie_instance and connection state."),
	  TEXT("table") },
	{ TEXT("playtest_status()"),
	  TEXT("Return current PIE/SIE lifecycle state plus sorted instances with pie_instance, map/path, net_mode, viewport, primary, and local-player identity."),
	  TEXT("table") },
	{ TEXT("playtest_read_state(opts)"),
	  TEXT("Read one active PIE actor's transform and named reflected properties. Exact selectors: actor (name/path), label, class (name/path), and/or tag; optional component and integer pie_instance. Each property returns {type, value, serialized}. Failures include stable status and sorted ambiguity candidates."),
	  TEXT("table") },
	{ TEXT("playtest_write_state(opts)"),
	  TEXT("Write one editable scalar property on an exact active PIE actor/component. Uses the same actor, label, class, tag, component, and pie_instance selectors as playtest_read_state plus property and typed value. Returns native readback with previous_serialized, value, and serialized."),
	  TEXT("table") },
	{ TEXT("playtest_time()"),
	  TEXT("Return current high-resolution editor time in seconds for custom playtest timing logic."),
	  TEXT("number") },
	{ TEXT("playtest_wait(seconds)"),
	  TEXT("Yield the Lua coroutine while the editor continues ticking, then return true."),
	  TEXT("boolean") },
	{ TEXT("playtest_wait_frames(frames)"),
	  TEXT("Yield until a fixed number of editor/game ticks have passed. Returns {ok, frames, message}."),
	  TEXT("table") },
	{ TEXT("playtest_wait_for_pie(opts?)"),
	  TEXT("Wait until PIE is active and has a PIE world. opts: {timeout=5.0, interval=0.05}. Returns assertion-style table."),
	  TEXT("table") },
	{ TEXT("playtest_wait_until(condition, opts?)"),
	  TEXT("Poll a Lua function or {lua='...'} condition until it returns truthy or times out. opts: {timeout=3.0, interval=0.05}."),
	  TEXT("table") },
	{ TEXT("playtest_assert(name, fn, opts?)"),
	  TEXT("Run a Lua assertion body and convert truthy/table results or errors into {ok, passed, name, message}."),
	  TEXT("table") },
	{ TEXT("playtest_observe(opts?)"),
	  TEXT("Capture one PIE viewport and return a description string; image is returned via the session image pipeline. opts: {pie_instance=0, capture_mode='scene'|'player_view', max_dimension=1024, wait_for_ready_ms=150}. scene is the backward-compatible raw 3D viewport and excludes screen-space UI. player_view captures the composed game viewport including UMG/Slate UI and fails explicitly if that view is unavailable."),
	  TEXT("string") },
	{ TEXT("playtest_screenshot_marker(opts?)"),
	  TEXT("Capture one PIE viewport as a lightweight hash marker. opts: {pie_instance=0}. Returns {ok, pie_instance, width, height, hash}."),
	  TEXT("table") },
	{ TEXT("playtest_assert_screenshot_changed(before, after?)"),
	  TEXT("Compare two screenshot markers, or compare before against a fresh capture when after is omitted. Returns {ok, passed, message}."),
	  TEXT("table") },
	{ TEXT("playtest_log_marker()"),
	  TEXT("Capture the current output log line count for scoped later assertions. Returns {ok, line, total_lines, path}."),
	  TEXT("table") },
	{ TEXT("playtest_log_contains(text, opts?)"),
	  TEXT("Search the output log for text, optionally since a marker. opts: {since=marker, case_sensitive=false}."),
	  TEXT("table") },
	{ TEXT("playtest_assert_log_contains(text, opts?)"),
	  TEXT("Wait for output log text to appear. opts: {since=marker, timeout=3.0, interval=0.05, case_sensitive=false}."),
	  TEXT("table") },
	{ TEXT("playtest_key(opts)"),
	  TEXT("Send a simulated key/button event to one PIE viewport. opts: {pie_instance=0, key='W', event='pressed'|'released'|'repeat'|'double_click', amount=1.0}."),
	  TEXT("table") },
	{ TEXT("playtest_axis(opts)"),
	  TEXT("Send a simulated analog axis event to one PIE viewport. opts: {pie_instance=0, key='Gamepad_LeftX', value=1.0, delta_time=0.016, samples=1}."),
	  TEXT("table") },
	{ TEXT("playtest_text(text, opts?)"),
	  TEXT("Send character input to one PIE viewport. opts: {pie_instance=0}."),
	  TEXT("table") },
	{ TEXT("playtest_click(opts?)"),
	  TEXT("Set one PIE viewport's mouse position and send a mouse button press/release. opts: {pie_instance=0, x=0.5, y=0.5, normalized=true, button='LeftMouseButton'}."),
	  TEXT("table") },
	{ TEXT("playtest_console(command, opts?)"),
	  TEXT("Execute a console command through one PIE instance's first player controller. opts: {pie_instance=0}. Returns output when the command emits a direct return string; stateful uses still require scoped readback."),
	  TEXT("table") }
};

REGISTER_LUA_BINDING(Playtest, PlaytestDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("playtest_preflight", [](sol::this_state S)
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		return MakeTerrainPreflightTable(S, InspectTerrainPIERisk(World));
	});
	Lua.set_function("playtest_status", [](sol::this_state S) -> sol::table
	{
		return MakeStatusTable(S);
	});

	Lua.set_function("playtest_read_state", [&Session](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::table Result = ReadPlaytestState(Opts, S);
		if (Result.get_or("ok", false))
		{
			sol::table ActorInfo = Result["actor"];
			Session.Log(FString::Printf(
				TEXT("[OK] playtest_read_state -> %s"),
				*NeoLuaStr::ToFString(ActorInfo.get_or<std::string>("path", ""))));
		}
		return Result;
	});

	Lua.set_function("playtest_write_state", [&Session](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::table Result = WritePlaytestState(Opts, S);
		if (Result.get_or("ok", false))
		{
			sol::table ActorInfo = Result["actor"];
			sol::table Written = Result["written"];
			Session.Log(FString::Printf(
				TEXT("[OK] playtest_write_state -> %s.%s = %s"),
				*NeoLuaStr::ToFString(
					ActorInfo.get_or<std::string>("path", "")),
				*NeoLuaStr::ToFString(
					Written.get_or<std::string>("name", "")),
				*NeoLuaStr::ToFString(
					Written.get_or<std::string>("serialized", ""))));
		}
		return Result;
	});

	Lua.set_function("playtest_time", []() -> double
	{
		return FPlatformTime::Seconds();
	});

	Lua.set_function("playtest_log_marker", [](sol::this_state S) -> sol::table
	{
		return MakeLogMarker(S);
	});

	Lua.set_function("playtest_log_contains", [](const std::string& Text, sol::optional<sol::table> Opts, sol::this_state S) -> sol::table
	{
		return FindLogText(S, NeoLuaStr::ToFString(Text), Opts);
	});

	Lua.set_function("playtest_screenshot_marker", [](sol::optional<sol::table> Opts, sol::this_state S) -> sol::table
	{
		return CaptureScreenshotMarker(S, Opts);
	});

	Lua.set_function("playtest_assert_screenshot_changed", [](sol::object BeforeObj, sol::object AfterObj, sol::this_state S) -> sol::table
	{
		FString BeforeHash;
		FString Error;
		if (!TryGetScreenshotHash(BeforeObj, BeforeHash, Error))
		{
			return MakeCheckTable(S, false, false, Error);
		}

		FString AfterHash;
		if (AfterObj.valid() && AfterObj != sol::lua_nil)
		{
			if (!TryGetScreenshotHash(AfterObj, AfterHash, Error))
			{
				return MakeCheckTable(S, false, false, Error);
			}
		}
		else
		{
			sol::table Captured = CaptureScreenshotMarker(S);
			if (!Captured.get_or("ok", false))
			{
				Error = NeoLuaStr::ToFString(Captured.get_or<std::string>("message", "Screenshot marker capture failed."));
				return MakeCheckTable(S, false, false, Error);
			}

			AfterHash = NeoLuaStr::ToFString(Captured.get_or<std::string>("hash", ""));
			if (AfterHash.IsEmpty())
			{
				return MakeCheckTable(S, false, false, TEXT("Screenshot marker has no hash."));
			}
		}

		const bool bChanged = !BeforeHash.Equals(AfterHash, ESearchCase::CaseSensitive);
		sol::table Result = MakeCheckTable(S, true, bChanged,
			bChanged ? TEXT("Screenshot changed.") : TEXT("Screenshot did not change."));
		Result["before_hash"] = TCHAR_TO_UTF8(*BeforeHash);
		Result["after_hash"] = TCHAR_TO_UTF8(*AfterHash);
		return Result;
	});

	Lua.set_function("playtest_start", [&Session](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		if (!GUnrealEd)
		{
			return MakeStatusTable(S, false, TEXT("UnrealEd engine is not available."));
		}

		if (GUnrealEd->IsPlaySessionInProgress())
		{
			return MakeStatusTable(S, true, TEXT("Play session is already active or queued."));
		}

		FRequestPlaySessionParams Params;
		Params.SessionDestination = EPlaySessionDestinationType::InProcess;
		Params.WorldType = EPlaySessionWorldType::PlayInEditor;
		TStrongObjectPtr<ULevelEditorPlaySettings> RequestedSettings;
		int32 RequestedClients = 1;
		EPlayNetMode RequestedNetworkMode = PIE_Standalone;
		bool bRequestedOneProcess = true;
		TOptional<int32> RequestedServerPort;
		bool bHasMultiplayerOptions = false;
		bool bUseNewWindow = false;

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();

			// Every client in its own floating game window (skips pinning the
			// primary into the level-editor viewport). Pixel streaming needs
			// this: per-client capture wants each client on its own SWindow.
			{
				TOptional<bool> UseNewWindowOption;
				FString UseNewWindowError;
				if (!TryReadOptionalBool(
						Opts, "use_new_window",
						UseNewWindowOption, UseNewWindowError))
				{
					return MakeStatusTable(S, false, UseNewWindowError);
				}
				bUseNewWindow = UseNewWindowOption.Get(false);
			}

			const FString Mode = NeoLuaStr::ToFString(Opts.get_or<std::string>("mode", "pie")).ToLower();
			if (Mode == TEXT("simulate") || Mode == TEXT("sie"))
			{
				Params.WorldType = EPlaySessionWorldType::SimulateInEditor;
			}
			else if (Mode != TEXT("pie") && Mode != TEXT("play"))
			{
				return MakeStatusTable(S, false, FString::Printf(TEXT("Unsupported playtest mode: %s"), *Mode));
			}

			const FString Map = NeoLuaStr::ToFString(Opts.get_or<std::string>("map", ""));
			if (!Map.IsEmpty())
			{
				Params.GlobalMapOverride = Map;
			}

			if (HasOption(Opts, "network_mode")
				&& HasOption(Opts, "net_mode"))
			{
				return MakeStatusTable(
					S, false,
					TEXT("Specify only network_mode, not both network_mode and net_mode."));
			}
			if (HasOption(Opts, "run_under_one_process")
				&& HasOption(Opts, "one_process"))
			{
				return MakeStatusTable(
					S, false,
					TEXT("Specify only run_under_one_process, not both aliases."));
			}

			bHasMultiplayerOptions =
				HasOption(Opts, "clients")
				|| HasOption(Opts, "network_mode")
				|| HasOption(Opts, "net_mode")
				|| HasOption(Opts, "run_under_one_process")
				|| HasOption(Opts, "one_process")
				|| HasOption(Opts, "server_port");
			if (bHasMultiplayerOptions)
			{
				if (Params.WorldType == EPlaySessionWorldType::SimulateInEditor)
				{
					return MakeStatusTable(
						S, false,
						TEXT("Multiplayer playtest options are not supported in simulate mode."));
				}

				TOptional<int32> ClientsOption;
				FString OptionError;
				if (!TryReadOptionalInteger(
						Opts, "clients", 1, 10,
						ClientsOption, OptionError))
				{
					return MakeStatusTable(S, false, OptionError);
				}
				RequestedClients = ClientsOption.Get(1);

				const char* NetworkModeKey =
					HasOption(Opts, "network_mode")
						? "network_mode"
						: "net_mode";
				if (HasOption(Opts, NetworkModeKey))
				{
					const sol::object NetworkModeObject =
						Opts[NetworkModeKey];
					if (!NetworkModeObject.is<std::string>())
					{
						return MakeStatusTable(
							S, false,
							TEXT("network_mode must be a string."));
					}
					const FString NetworkModeValue =
						NeoLuaStr::ToFString(
							NetworkModeObject.as<std::string>());
					if (!TryParsePlayNetMode(
							NetworkModeValue,
							RequestedNetworkMode))
					{
						return MakeStatusTable(
							S, false,
							FString::Printf(
								TEXT("Unsupported network_mode: %s"),
								*NetworkModeValue));
					}
				}

				const char* OneProcessKey =
					HasOption(Opts, "run_under_one_process")
						? "run_under_one_process"
						: "one_process";
				TOptional<bool> OneProcessOption;
				if (!TryReadOptionalBool(
						Opts, OneProcessKey,
						OneProcessOption, OptionError))
				{
					return MakeStatusTable(S, false, OptionError);
				}
				bRequestedOneProcess = OneProcessOption.Get(true);
				if (RequestedClients > 1 && !bRequestedOneProcess)
				{
					return MakeStatusTable(
						S, false,
						TEXT("clients greater than 1 require run_under_one_process=true for deterministic targeting."));
				}
				if (RequestedClients > 1
					&& GEditor
					&& !GEditor->bAllowMultiplePIEWorlds)
				{
					return MakeStatusTable(
						S, false,
						TEXT("This editor does not allow multiple in-process PIE worlds."));
				}

				if (!TryReadOptionalInteger(
						Opts, "server_port", 1, 65535,
						RequestedServerPort, OptionError))
				{
					return MakeStatusTable(S, false, OptionError);
				}

				RequestedSettings.Reset(
					NewObject<ULevelEditorPlaySettings>(
						GetTransientPackage()));
				if (!RequestedSettings.IsValid())
				{
					return MakeStatusTable(
						S, false,
						TEXT("Failed to allocate transient play settings."));
				}

				RequestedSettings->bLaunchSeparateServer = false;
				RequestedSettings->SetPlayNetMode(
					RequestedNetworkMode);
				RequestedSettings->SetRunUnderOneProcess(
					bRequestedOneProcess);
				RequestedSettings->SetPlayNumberOfClients(
					RequestedClients);
				if (RequestedServerPort.IsSet())
				{
					RequestedSettings->SetServerPort(
						static_cast<uint16>(
							RequestedServerPort.GetValue()));
				}

				EPlayNetMode StoredNetworkMode = PIE_Standalone;
				bool bStoredOneProcess = false;
				int32 StoredClients = 0;
				const bool bNetworkModeRead =
					RequestedSettings->GetPlayNetMode(
						StoredNetworkMode);
				const bool bOneProcessRead =
					RequestedSettings->GetRunUnderOneProcess(
						bStoredOneProcess);
				const bool bClientsRead =
					RequestedSettings->GetPlayNumberOfClients(
						StoredClients);
				if (!bNetworkModeRead
					|| !bOneProcessRead
					|| !bClientsRead
					|| StoredNetworkMode != RequestedNetworkMode
					|| bStoredOneProcess != bRequestedOneProcess
					|| StoredClients != RequestedClients)
				{
					return MakeStatusTable(
						S, false,
						TEXT("Transient multiplayer play settings failed readback."));
				}
				if (RequestedServerPort.IsSet())
				{
					uint16 StoredServerPort = 0;
					if (!RequestedSettings->GetServerPort(
							StoredServerPort)
						|| StoredServerPort !=
							static_cast<uint16>(
								RequestedServerPort.GetValue()))
					{
						return MakeStatusTable(
							S, false,
							TEXT("Transient server_port failed readback."));
					}
				}
				Params.EditorPlaySettings =
					RequestedSettings.Get();
			}
		}

		if (FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			TSharedPtr<IAssetViewport> ActiveLevelViewport = LevelEditorModule->GetFirstActiveViewport();
			if (ActiveLevelViewport.IsValid())
			{
				if (!bUseNewWindow)
				{
					Params.DestinationSlateViewport = ActiveLevelViewport;
				}

				if (Params.WorldType == EPlaySessionWorldType::PlayInEditor && GUnrealEd->CheckForPlayerStart() == nullptr)
				{
					Params.StartLocation = ActiveLevelViewport->GetAssetViewportClient().GetViewLocation();
					Params.StartRotation = ActiveLevelViewport->GetAssetViewportClient().GetViewRotation();
				}
			}
		}

		UWorld* SourceWorld = GEditor->GetEditorWorldContext().World();
		const FPlaytestTerrainPreflight Risk = InspectTerrainPIERisk(SourceWorld);
		if (IsUncheckedTerrainMapOverride(Risk, Params.GlobalMapOverride, SourceWorld))
		{
			return MakeStatusTable(S, false, TEXT("The map override has not been inspected for embedded Nanite meshes while SM6 targets are missing. Load that map in the editor first and retry, or configure SM6 and restart. No PIE session was queued."));
		}
		if (Risk.IsBlocked())
		{
			Session.Log(TEXT("[FAIL] playtest_start -> missing SM6 with world-owned Nanite terrain"));
			return MakeTerrainPreflightTable(S, Risk);
		}
		GUnrealEd->RequestPlaySession(Params);
		Session.Log(TEXT("[OK] playtest_start -> requested Play In Editor session"));
		sol::table Result =
			MakeStatusTable(S, true, TEXT("Play session requested."));
		if (bHasMultiplayerOptions)
		{
			sol::state_view Lua(S);
			sol::table Requested = Lua.create_table();
			Requested["clients"] = RequestedClients;
			Requested["network_mode"] =
				TCHAR_TO_UTF8(
					PlayNetModeName(RequestedNetworkMode));
			Requested["run_under_one_process"] =
				bRequestedOneProcess;
			if (RequestedServerPort.IsSet())
			{
				Requested["server_port"] =
					RequestedServerPort.GetValue();
			}
			Result["requested"] = Requested;
		}
		return Result;
	});

	Lua.set_function("playtest_stop", [&Session](sol::this_state S) -> sol::table
	{
		if (!GUnrealEd)
		{
			return MakeStatusTable(S, false, TEXT("UnrealEd engine is not available."));
		}

		if (GUnrealEd->IsPlaySessionRequestQueued() && !GUnrealEd->IsPlayingSessionInEditor())
		{
			GUnrealEd->CancelRequestPlaySession();
			Session.Log(TEXT("[OK] playtest_stop -> canceled queued play request"));
			return MakeStatusTable(S, true, TEXT("Queued play session canceled."));
		}

		if (!GUnrealEd->IsPlayingSessionInEditor())
		{
			return MakeStatusTable(S, true, TEXT("No active play session."));
		}

		GUnrealEd->RequestEndPlayMap();
		Session.Log(TEXT("[OK] playtest_stop -> requested end play"));
		return MakeStatusTable(S, true, TEXT("End play requested."));
	});

	Lua.set_function("playtest_key", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		FPlaytestInputTarget Target;
		FString Error;
		TOptional<int32> PIEInstance;
		if (!TryReadPIEInstance(Opts, PIEInstance, Error)
			|| !RequireInputTarget(PIEInstance, Target, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}

		const FString KeyName = NeoLuaStr::ToFString(Opts.get_or<std::string>("key", ""));
		if (KeyName.IsEmpty())
		{
			return MakeActionTable(S, false, false, TEXT("playtest_key requires opts.key."));
		}

		const FKey Key = ParseInputKey(KeyName);
		if (!Key.IsValid())
		{
			return MakeActionTable(S, false, false, FString::Printf(TEXT("Unknown input key: %s"), *KeyName));
		}

		EInputEvent Event = IE_Pressed;
		const FString EventName = NeoLuaStr::ToFString(Opts.get_or<std::string>("event", "pressed"));
		if (!ParseInputEvent(EventName, Event))
		{
			return MakeActionTable(S, false, false, FString::Printf(TEXT("Unsupported input event: %s"), *EventName));
		}

		const float Amount = static_cast<float>(Opts.get_or("amount", 1.0));
		const bool bConsumed = SendPlaytestKey(Key, Event, Amount, Target);
		sol::table Result = MakeActionTable(
			S, true, bConsumed,
			FString::Printf(
				TEXT("Sent key %s %s"),
				*Key.ToString(), *EventName));
		AddInputTargetIdentity(Result, Target);
		return Result;
	});

	Lua.set_function("playtest_axis", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		FPlaytestInputTarget Target;
		FString Error;
		TOptional<int32> PIEInstance;
		if (!TryReadPIEInstance(Opts, PIEInstance, Error)
			|| !RequireInputTarget(PIEInstance, Target, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}

		const FString KeyName = NeoLuaStr::ToFString(Opts.get_or<std::string>("key", ""));
		if (KeyName.IsEmpty())
		{
			return MakeActionTable(S, false, false, TEXT("playtest_axis requires opts.key."));
		}

		const FKey Key = ParseInputKey(KeyName);
		if (!Key.IsValid())
		{
			return MakeActionTable(S, false, false, FString::Printf(TEXT("Unknown input key: %s"), *KeyName));
		}

		const float Value = static_cast<float>(Opts.get_or("value", 0.0));
		const float DeltaTime = static_cast<float>(Opts.get_or("delta_time", 1.0 / 60.0));
		const int32 NumSamples = static_cast<int32>(Opts.get_or("samples", 1));
		const bool bConsumed = SendPlaytestAxis(Key, Value, DeltaTime, NumSamples, Target);
		sol::table Result = MakeActionTable(
			S, true, bConsumed,
			FString::Printf(
				TEXT("Sent axis %s=%0.3f"),
				*Key.ToString(), Value));
		AddInputTargetIdentity(Result, Target);
		return Result;
	});

	Lua.set_function("playtest_text", [](const std::string& Text, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		FPlaytestInputTarget Target;
		FString Error;
		TOptional<int32> PIEInstance;
		if (OptsOpt.has_value()
			&& !TryReadPIEInstance(OptsOpt.value(), PIEInstance, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}
		if (!RequireInputTarget(PIEInstance, Target, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}

		const FString UEText = NeoLuaStr::ToFString(Text);
		bool bAnyConsumed = false;
		for (const TCHAR Character : UEText)
		{
			bAnyConsumed |= Target.Client->InputChar(Target.Viewport, 0, Character);
		}

		sol::table Result = MakeActionTable(
			S, true, bAnyConsumed,
			FString::Printf(
				TEXT("Sent %d text character(s)"), UEText.Len()));
		AddInputTargetIdentity(Result, Target);
		return Result;
	});

	Lua.set_function("playtest_click", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		FPlaytestInputTarget Target;
		FString Error;
		TOptional<int32> PIEInstance;
		if (OptsOpt.has_value()
			&& !TryReadPIEInstance(OptsOpt.value(), PIEInstance, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}
		if (!RequireInputTarget(PIEInstance, Target, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}

		FString ButtonName = TEXT("LeftMouseButton");
		double X = 0.5;
		double Y = 0.5;
		bool bNormalized = true;

		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			ButtonName = NeoLuaStr::ToFString(Opts.get_or<std::string>("button", "LeftMouseButton"));
			X = Opts.get_or("x", 0.5);
			Y = Opts.get_or("y", 0.5);
			bNormalized = Opts.get_or("normalized", true);
		}

		const FKey Button = ParseInputKey(ButtonName);
		if (!Button.IsValid())
		{
			return MakeActionTable(S, false, false, FString::Printf(TEXT("Unknown mouse button key: %s"), *ButtonName));
		}

		const FIntPoint Size = Target.Viewport->GetSizeXY();
		int32 MouseX = static_cast<int32>(X);
		int32 MouseY = static_cast<int32>(Y);
		if (bNormalized)
		{
			MouseX = FMath::RoundToInt(FMath::Clamp(X, 0.0, 1.0) * FMath::Max(0, Size.X - 1));
			MouseY = FMath::RoundToInt(FMath::Clamp(Y, 0.0, 1.0) * FMath::Max(0, Size.Y - 1));
		}
		Target.Viewport->SetMouse(MouseX, MouseY);

		const bool bPressed = SendPlaytestKey(Button, IE_Pressed, 1.0f, Target);
		const bool bReleased = SendPlaytestKey(Button, IE_Released, 1.0f, Target);
		sol::table Result = MakeActionTable(S, true, bPressed || bReleased,
			FString::Printf(TEXT("Clicked %s at %d,%d"), *Button.ToString(), MouseX, MouseY));
		AddInputTargetIdentity(Result, Target);
		return Result;
	});

	Lua.set_function("playtest_console", [](const std::string& Command, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		FPlaytestInputTarget Target;
		FString Error;
		TOptional<int32> PIEInstance;
		if (OptsOpt.has_value()
			&& !TryReadPIEInstance(OptsOpt.value(), PIEInstance, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}
		if (!RequireInputTarget(PIEInstance, Target, Error))
		{
			return MakeActionTable(S, false, false, Error);
		}

		if (!Target.World)
		{
			return MakeActionTable(S, false, false, TEXT("No PIE world found for console command."));
		}

		APlayerController* PC = Target.World->GetFirstPlayerController();
		if (!PC)
		{
			return MakeActionTable(S, false, false, TEXT("No PIE player controller found for console command."));
		}

		const FString UECommand = NeoLuaStr::ToFString(Command);
		const FString Output = PC->ConsoleCommand(UECommand, true);

		sol::table Result = MakeActionTable(S, true, true, FString::Printf(TEXT("Executed console command: %s"), *UECommand));
		Result["output"] = TCHAR_TO_UTF8(*Output);
		AddInputTargetIdentity(Result, Target);
		return Result;
	});

	lua_State* L = Lua.lua_state();
	lua_pushcclosure(L, &PlaytestWaitLuaCFunc, 0);
	lua_setglobal(L, "playtest_wait");

	lua_pushcclosure(L, &PlaytestWaitFramesLuaCFunc, 0);
	lua_setglobal(L, "playtest_wait_frames");

	lua_pushcclosure(L, &PlaytestAddClientLuaCFunc, 0);
	lua_setglobal(L, "playtest_add_client");

	lua_pushcclosure(L, &PlaytestObserveLuaCFunc, 0);
	lua_setglobal(L, "playtest_observe");

	Lua.script(R"NSAI_PLAYTEST(
function playtest_wait_until(condition, opts)
    opts = opts or {}
    local timeout = math.max(0, math.min(tonumber(opts.timeout or 3.0) or 3.0, 120.0))
    local interval = math.max(0.001, math.min(tonumber(opts.interval or 0.05) or 0.05, 5.0))
    local started = playtest_time()
    local deadline = started + timeout
    local attempts = 0
    local last_value = nil

    local fn = condition
    if type(condition) == "table" then
        local code = condition.lua or condition[1]
        if type(code) ~= "string" then
            return { ok = false, passed = false, message = "playtest_wait_until table condition requires lua string.", attempts = 0 }
        end
        local chunk, err = load("return (" .. code .. ")")
        if not chunk then
            chunk, err = load(code)
        end
        if not chunk then
            return { ok = false, passed = false, message = err or "Could not compile wait condition.", attempts = 0 }
        end
        fn = function()
            return chunk()
        end
    end

    if type(fn) ~= "function" then
        return { ok = false, passed = false, message = "playtest_wait_until requires a function or {lua='...'} condition.", attempts = 0 }
    end

    while playtest_time() <= deadline do
        attempts = attempts + 1
        local ok, value = pcall(fn)
        if not ok then
            return {
                ok = false,
                passed = false,
                message = tostring(value),
                attempts = attempts,
                elapsed = playtest_time() - started,
            }
        end
        last_value = value
        if value then
            return {
                ok = true,
                passed = true,
                message = "Condition passed.",
                attempts = attempts,
                elapsed = playtest_time() - started,
                value = value,
            }
        end
        playtest_wait(interval)
    end

    return {
        ok = false,
        passed = false,
        message = "Timed out waiting for condition.",
        attempts = attempts,
        elapsed = playtest_time() - started,
        value = last_value,
    }
end

function playtest_wait_for_pie(opts)
    opts = opts or {}
    return playtest_wait_until(function()
        local status = playtest_status()
        return status.playing and status.has_pie_world
    end, {
        timeout = opts.timeout or 5.0,
        interval = opts.interval or 0.05,
    })
end

function playtest_assert(name, fn, opts)
    opts = opts or {}
    if type(name) == "function" and fn == nil then
        fn = name
        name = "playtest assertion"
    end
    if type(fn) ~= "function" then
        return { ok = false, passed = false, name = tostring(name), message = "playtest_assert requires a function." }
    end

    local started = playtest_time()
    local ok, value, reason = pcall(fn)
    local result = {
        ok = false,
        passed = false,
        name = tostring(name or "playtest assertion"),
        elapsed = playtest_time() - started,
    }

    if not ok then
        result.message = tostring(value)
        return result
    end

    if type(value) == "table" then
        local passed = value.passed
        if passed == nil then
            passed = value.ok
        end
        result.ok = passed == true
        result.passed = passed == true
        result.message = value.message or (result.passed and "Assertion passed." or "Assertion failed.")
        result.value = value
        return result
    end

    result.ok = value and true or false
    result.passed = result.ok
    result.message = tostring(reason or (result.passed and "Assertion passed." or "Assertion failed."))
    result.value = value
    result.reason = reason
    return result
end

function playtest_assert_log_contains(text, opts)
    opts = opts or {}
    local timeout = opts.timeout or 3.0
    local interval = opts.interval or 0.05
    local found_result = nil
    local waited = playtest_wait_until(function()
        found_result = playtest_log_contains(text, {
            since = opts.since,
            case_sensitive = opts.case_sensitive or false,
        })
        return found_result.ok and found_result.found
    end, { timeout = timeout, interval = interval })

    if waited.passed then
        return {
            ok = true,
            passed = true,
            found = true,
            message = found_result.message,
            line = found_result.line,
            text = found_result.text,
            result = found_result,
            elapsed = waited.elapsed,
        }
    end

    return {
        ok = false,
        passed = false,
        found = false,
        message = "Timed out waiting for log text: " .. tostring(text),
        result = found_result,
        elapsed = waited.elapsed,
    }
end
)NSAI_PLAYTEST");
});

#if WITH_DEV_AUTOMATION_TESTS && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoPlaytestNaniteSM6Preflight,
    "NeoStack.Playtest.NaniteSM6Preflight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoPlaytestNaniteSM6Preflight::RunTest(const FString&)
{
    TestTrue(TEXT("default SM5 D3D targets reproduce missing-SM6 predicate"), MissingD3DSM6({TEXT("PCD3D_SM5")}, {TEXT("PCD3D_SM5")}, {}));
    TestFalse(TEXT("configured D3D12 SM6 satisfies engine predicate"), MissingD3DSM6({TEXT("PCD3D_SM5")}, {TEXT("PCD3D_SM6")}, {}));
    TestFalse(TEXT("legacy TargetedRHIs SM6 is accepted exactly as engine does"), MissingD3DSM6({TEXT("PCD3D_SM5")}, {TEXT("PCD3D_SM5")}, {TEXT("PCD3D_SM6")}));
    TestFalse(TEXT("no D3D target is not a D3D warning"), MissingD3DSM6({}, {}, {}));
    FPlaytestTerrainPreflight Risk;
    Risk.bMissingSM6 = true;
    TestFalse(TEXT("ordinary non-Nanite SM5 world is allowed"), Risk.IsBlocked());
    Risk.UnloadedCompiledSectionCount = 8;
    TestFalse(TEXT("unloaded sections alone do not prove Nanite"), Risk.IsBlocked());
    Risk.NanitePipelineCount = 1;
    TestTrue(TEXT("Nanite compiled pipeline with missing SM6 is refused before PIE"), Risk.IsBlocked());
    Risk.NanitePipelineCount = 0;
    Risk.LoadedNaniteMeshCount = 1;
    TestTrue(TEXT("existing embedded Nanite output with missing SM6 is refused"), Risk.IsBlocked());
    Risk.bMissingSM6 = false;
    TestFalse(TEXT("SM6 allows embedded Nanite output"), Risk.IsBlocked());
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoPlaytestTerrainReflectionPreflight,
    "NeoStack.Playtest.TerrainReflectionPreflight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoPlaytestTerrainReflectionPreflight::RunTest(const FString&)
{
    UClass* PipelineClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.TransformerPipeline"));
    UClass* DefinitionClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.MeshPartitionDefinition"));
    UClass* TerrainClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.MeshPartition"));
    UClass* CompiledClass = FindObject<UClass>(nullptr, TEXT("/Script/MeshPartition.CompiledSection"));
    UScriptStruct* Transformer = FindObject<UScriptStruct>(nullptr, TEXT("/Script/MeshPartitionEditor.StaticMeshTransformer"));
    if (!PipelineClass || !DefinitionClass || !TerrainClass || !CompiledClass || !Transformer)
    {
        AddWarning(TEXT("MeshPartition and MeshPartitionEditor must be enabled/loaded for reflection fixture coverage; fixture skipped"));
        return true;
    }
    TestEqual(TEXT("actor descriptor native class path matches generated class"), FTopLevelAssetPath(CompiledClass).ToString(), FString(TEXT("/Script/MeshPartition.CompiledSection")));
    TestNotNull(TEXT("terrain source definition field is reflected as MegaMeshDefinition"), FindFProperty<FObjectPropertyBase>(TerrainClass, TEXT("MegaMeshDefinition")));
    TStrongObjectPtr<UObject> Pipeline(NewObject<UObject>(GetTransientPackage(), PipelineClass));
    TStrongObjectPtr<UObject> Definition(NewObject<UObject>(GetTransientPackage(), DefinitionClass));
    FArrayProperty* Array = FindFProperty<FArrayProperty>(PipelineClass, TEXT("Transformers"));
    FStructProperty* EntryProperty = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
    TestNotNull(TEXT("pipeline has a reflected struct array"), EntryProperty);
    if (!EntryProperty) return false;
    TestTrue(TEXT("UHT represents TInstancedStruct as FInstancedStruct"), EntryProperty->Struct == FInstancedStruct::StaticStruct());
    TestEqual(TEXT("reflected entry size matches FInstancedStruct"), EntryProperty->GetSize(), int32(sizeof(FInstancedStruct)));
    if (EntryProperty->Struct != FInstancedStruct::StaticStruct() || EntryProperty->GetSize() != sizeof(FInstancedStruct)) return false;
    FScriptArrayHelper Entries(Array, Array->ContainerPtrToValuePtr<void>(Pipeline.Get()));
    Entries.AddValues(1);
    FInstancedStruct* Entry = reinterpret_cast<FInstancedStruct*>(Entries.GetRawPtr(0));
    Entry->InitializeAs(Transformer);
    TestTrue(TEXT("real StaticMeshTransformer defaults Nanite enabled"), PipelineUsesNanite(Pipeline.Get()));

    FArrayProperty* Variants = FindFProperty<FArrayProperty>(DefinitionClass, TEXT("CompiledSectionBuildVariants"));
    FStructProperty* VariantStruct = Variants ? CastField<FStructProperty>(Variants->Inner) : nullptr;
    FObjectPropertyBase* PipelineField = VariantStruct ? FindFProperty<FObjectPropertyBase>(VariantStruct->Struct, TEXT("TransformerPipeline")) : nullptr;
    TestNotNull(TEXT("compiled variant inherits reflected pipeline field"), PipelineField);
    if (!PipelineField) return false;
    FScriptArrayHelper VariantEntries(Variants, Variants->ContainerPtrToValuePtr<void>(Definition.Get()));
    if (!VariantEntries.Num()) VariantEntries.AddValues(1);
    PipelineField->SetObjectPropertyValue_InContainer(VariantEntries.GetRawPtr(0), Pipeline.Get());
    TestTrue(TEXT("real definition follows pipeline to Nanite flag"), DefinitionUsesNanite(Definition.Get()));
    FBoolProperty* Nanite = FindFProperty<FBoolProperty>(Transformer, TEXT("bUseNanite"));
    TestNotNull(TEXT("real transformer exposes bUseNanite"), Nanite);
    if (!Nanite) return false;
    Nanite->SetPropertyValue_InContainer(Entry->GetMutableMemory(), false);
    TestFalse(TEXT("real non-Nanite pipeline is allowed"), PipelineUsesNanite(Pipeline.Get()));
    TestFalse(TEXT("definition no longer reports Nanite when disabled"), DefinitionUsesNanite(Definition.Get()));
    PipelineField->SetObjectPropertyValue_InContainer(VariantEntries.GetRawPtr(0), nullptr);
    TestFalse(TEXT("null pipeline is handled without dereference"), DefinitionUsesNanite(Definition.Get()));
    return true;
}
#endif
