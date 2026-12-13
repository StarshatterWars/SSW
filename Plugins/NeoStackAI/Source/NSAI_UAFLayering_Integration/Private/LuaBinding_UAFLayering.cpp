// Copyright 2026 Betide Studio. All Rights Reserved.
//
// UAF Layer Stack authoring and runtime layer events (UE 5.8, UAFLayering plugin).
//
// Engine facts this binding is built on (all UE 5.8, Engine/Plugins/Experimental/UAF):
//  - UUAFLayeringUtils (UAFLayering/Public/UAFLayeringUtils.h:14-42) is the only BlueprintCallable
//    surface. Every static returns void and silently no-ops for a null component, NAME_None /
//    INDEX_NONE selectors or a null stack path (Private/UAFLayeringUtils.cpp:9-83), so this file
//    validates the layer name/index against the loaded asset before calling it. The UCLASS has no
//    access specifier (UAFLayeringUtils.h:15-18), so every static is private C++ and only reachable
//    through its UFUNCTION: the events are invoked via FindFunctionByName + ProcessEvent on the CDO
//    (InvokeLayeringUtil below) with the UHT parameter names UAFComponent / LayerName / LayerIndex /
//    LayerStackPath / Weight.
//  - The runtime trait matches (LayerName == Event.LayerName || LayerIndex == Event.LayerIndex)
//    && LayerStackPath == Event.LayerStackAssetPath (Private/Traits/LayerDataProviderTrait.cpp:185-200).
//    LayerIndex counts the base layer as 0 (UAFLayerStack_EditorData.cpp GetIndexForLayer, Include),
//    and the base layer has no blend provider, so runtime index 0 never matches. info() mirrors it.
//  - UUAFLayerStack_EditorData, UUAFLayer, FUAFDefaultBlendProvider and FUAFLayerAssetProvider live in
//    Internal headers and their mutators are not exported (UAFLayeringUncookedOnly/Internal/...).
//    All layer editing here is reflection over their UPROPERTYs, mirroring
//    UUAFLayerStack_EditorData::AddDefaultAssetBasedLayer / RemoveLayer / IsLayerNameValid
//    (Private/UAFLayerStack_EditorData.cpp:231-248, 323-351, 425-453).
//  - Layers saved with LayerState == Disabled are skipped by the compile
//    (UAFLayerStack_EditorData.cpp:85-88); runtime enable cannot revive them.
//  - UUAFComponent::SetAsset is only legal while unregistered (Component/AnimNextComponent.h:256,
//    Private/Component/AnimNextComponent.cpp:660-666); bind_component brackets it with
//    UnregisterComponent/RegisterComponent.
//  - There is no public getter for the trait's EffectiveLayerWeight; read_pose observes the output
//    USkeletalMeshComponent instead.
//  - UUAFRigVMAsset::CompilationState is written only by the outermost FCompilationScope destructor
//    (UAFUncookedOnly/Private/UAFCompilationScope.cpp:93, 198-211) and RequestVMRecompilation defers
//    while a recompile bracket is open (AnimNextRigVMAssetEditorData.cpp:258-268, 1478-1489), so the
//    authoring verbs close their scope before reading the state back (NotifyAndCompile below).
//  - Editor-world systems allocated with InitMethod != InitializeAndRun are disabled after their
//    first update (Module/ModuleTickFunction.cpp:89-101, AnimNextModuleInstance.cpp:271-274) while
//    GetSystemReference() stays valid; the runtime verbs refuse them with status system_paused.

#ifndef WITH_NSAI_UAFLAYERING_INTEGRATION
#define WITH_NSAI_UAFLAYERING_INTEGRATION 0
#endif
#include "UAFLayeringExtensionBinding.h"
#if WITH_NSAI_UAFLAYERING_INTEGRATION

#include "Misc/EngineVersionComparison.h"
#include "Misc/EngineVersion.h"
#include "Interfaces/IPluginManager.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/LuaOwnedTransaction.h"

// UAF public headers
#include "UAFLayeringUtils.h"
#include "Component/AnimNextComponent.h"
#include "AnimNextRigVMAsset.h"
#include "UAF/UAFAssetFactory.h"
#include "UAF/UAFAssetData.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAFCompilationScope.h"

// Engine / editor
#include "Editor.h"
#include "UnrealEdGlobals.h"
#include "Editor/UnrealEdEngine.h"
#include "ScopedTransaction.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Components/SkeletalMeshComponent.h"
#include "AnimationRuntime.h"
#include "ReferenceSkeleton.h"
#include "Factories/Factory.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>
#include <limits>

#define LOCTEXT_NAMESPACE "NSAIUAFLayering"

namespace NSAIUAFLayeringExtension
{
namespace
{
	// ---------------------------------------------------------------------------------------
	// Class / struct paths (resolved by reflection; no Internal engine includes)
	// ---------------------------------------------------------------------------------------
	const TCHAR* LayerStackClassPath = TEXT("/Script/UAFLayering.UAFLayerStack");
	const TCHAR* EditorDataClassPath = TEXT("/Script/UAFLayeringUncookedOnly.UAFLayerStack_EditorData");
	const TCHAR* LayerClassPath = TEXT("/Script/UAFLayeringUncookedOnly.UAFLayer");
	const TCHAR* BaseLayerClassPath = TEXT("/Script/UAFLayeringUncookedOnly.UAFBaseLayer");
	const TCHAR* DefaultBlendProviderStructName = TEXT("UAFDefaultBlendProvider");
	const TCHAR* AssetProviderStructName = TEXT("UAFLayerAssetProvider");
	const TCHAR* UAFAssetDataStructPath = TEXT("/Script/UAF.UAFAssetData");

	std::string Str(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }

	UClass* ResolveClassByPath(const TCHAR* Path)
	{
		UClass* Class = FindObject<UClass>(nullptr, Path);
		if (!Class)
		{
			Class = LoadObject<UClass>(nullptr, Path);
		}
		return Class;
	}

	UScriptStruct* ResolveStructByPath(const TCHAR* Path)
	{
		UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, Path);
		if (!Struct)
		{
			Struct = LoadObject<UScriptStruct>(nullptr, Path);
		}
		return Struct;
	}

	// Own-transaction rule: the mutating verbs use the shared
	// FNeoOwnedScopedTransaction (Lua/LuaOwnedTransaction.h) and only CancelIfOwned().

	sol::table Fail(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error, const TCHAR* Status = TEXT("error"))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = Str(Status);
		Result["error"] = Str(Error);
		Result["message"] = Str(Error);
		return Result;
	}

	FString EngineVersionString()
	{
		return FEngineVersion::Current().ToString(EVersionComponent::Patch);
	}

	bool IsLayerStackClass(const UClass* Class)
	{
		UClass* LayerStackClass = ResolveClassByPath(LayerStackClassPath);
		return Class && LayerStackClass && Class->IsChildOf(LayerStackClass);
	}

	// ---------------------------------------------------------------------------------------
	// Reflection views over the layer stack editor data
	// ---------------------------------------------------------------------------------------
	struct FLayerProps
	{
		FNameProperty* Name = nullptr;
		FEnumProperty* State = nullptr;
		FStructProperty* Content = nullptr;
		FStructProperty* Blend = nullptr;

		bool Resolve(const UClass* LayerClass, FString& Error)
		{
			Name = FindFProperty<FNameProperty>(LayerClass, TEXT("LayerName"));
			State = FindFProperty<FEnumProperty>(LayerClass, TEXT("LayerState"));
			Content = FindFProperty<FStructProperty>(LayerClass, TEXT("LayerContentProvider"));
			Blend = FindFProperty<FStructProperty>(LayerClass, TEXT("LayerBlendProvider"));
			if (!Name || !State || !Content || !Blend)
			{
				Error = TEXT("reflection contract changed: UUAFLayer no longer exposes LayerName/LayerState/LayerContentProvider/LayerBlendProvider");
				return false;
			}
			return true;
		}

		FInstancedStruct* BlendStruct(UObject* Layer) const { return Blend->ContainerPtrToValuePtr<FInstancedStruct>(Layer); }
		FInstancedStruct* ContentStruct(UObject* Layer) const { return Content->ContainerPtrToValuePtr<FInstancedStruct>(Layer); }
		FName GetName(const UObject* Layer) const { return Name->GetPropertyValue_InContainer(Layer); }
		void SetName(UObject* Layer, FName Value) const { Name->SetPropertyValue_InContainer(Layer, Value); }
	};

	struct FStackView
	{
		UUAFRigVMAsset* Asset = nullptr;
		UObject* EditorData = nullptr;
		FObjectProperty* BaseLayerProperty = nullptr;
		FArrayProperty* LayersProperty = nullptr;
		FLayerProps LayerProps;

		UObject* BaseLayer() const
		{
			return BaseLayerProperty ? BaseLayerProperty->GetObjectPropertyValue_InContainer(EditorData) : nullptr;
		}

		// Non-base layers in array order.
		TArray<UObject*> Layers() const
		{
			TArray<UObject*> Out;
			if (!LayersProperty) { return Out; }
			FScriptArrayHelper Helper(LayersProperty, LayersProperty->ContainerPtrToValuePtr<void>(EditorData));
			FObjectProperty* Inner = CastField<FObjectProperty>(LayersProperty->Inner);
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				Out.Add(Inner ? Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)) : nullptr);
			}
			return Out;
		}

		// Base layer first, then the layers: the engine's GetAllLayers order and index convention.
		TArray<UObject*> AllLayers() const
		{
			TArray<UObject*> Out;
			Out.Add(BaseLayer());
			Out.Append(Layers());
			return Out;
		}

		FString Path() const { return Asset ? Asset->GetPathName() : FString(); }
	};

	bool ResolveStack(const FString& InPath, FStackView& Out, FString& Error)
	{
		if (InPath.IsEmpty())
		{
			Error = TEXT("layer stack path is required");
			return false;
		}
		UObject* Object = NeoLuaAsset::Resolve<UObject>(InPath);
		if (!Object)
		{
			Object = NeoLuaAsset::ResolveWithRegistry(InPath);
		}
		if (!Object)
		{
			Error = FString::Printf(TEXT("layer stack asset not found: %s"), *InPath);
			return false;
		}
		if (!IsLayerStackClass(Object->GetClass()))
		{
			Error = FString::Printf(TEXT("%s is a %s, not a UAFLayerStack"), *InPath, *Object->GetClass()->GetName());
			return false;
		}
		Out.Asset = Cast<UUAFRigVMAsset>(Object);
		if (!Out.Asset)
		{
			Error = TEXT("reflection contract changed: UAFLayerStack is no longer a UUAFRigVMAsset");
			return false;
		}
		FObjectProperty* EditorDataProperty = FindFProperty<FObjectProperty>(Object->GetClass(), TEXT("EditorData"));
		Out.EditorData = EditorDataProperty ? EditorDataProperty->GetObjectPropertyValue_InContainer(Object) : nullptr;
		if (!Out.EditorData)
		{
			Error = FString::Printf(TEXT("%s has no EditorData (cooked or unloaded editor data)"), *InPath);
			return false;
		}
		UClass* EditorDataClass = ResolveClassByPath(EditorDataClassPath);
		if (!EditorDataClass || !Out.EditorData->GetClass()->IsChildOf(EditorDataClass))
		{
			Error = FString::Printf(TEXT("%s editor data is %s, expected UAFLayerStack_EditorData"), *InPath, *Out.EditorData->GetClass()->GetName());
			return false;
		}
		Out.BaseLayerProperty = FindFProperty<FObjectProperty>(Out.EditorData->GetClass(), TEXT("BaseLayer"));
		Out.LayersProperty = FindFProperty<FArrayProperty>(Out.EditorData->GetClass(), TEXT("Layers"));
		if (!Out.BaseLayerProperty || !Out.LayersProperty || !CastField<FObjectProperty>(Out.LayersProperty->Inner))
		{
			Error = TEXT("reflection contract changed: UAFLayerStack_EditorData no longer exposes BaseLayer/Layers");
			return false;
		}
		UClass* LayerClass = ResolveClassByPath(LayerClassPath);
		if (!LayerClass || !Out.LayerProps.Resolve(LayerClass, Error))
		{
			if (Error.IsEmpty()) { Error = TEXT("reflection contract changed: UAFLayer class missing"); }
			return false;
		}
		return true;
	}

	// ---- enum helpers -----------------------------------------------------------------------
	FString ReadEnumName(const FEnumProperty* Prop, const void* Container)
	{
		if (!Prop || !Prop->GetEnum()) { return FString(); }
		const int64 Value = Prop->GetUnderlyingProperty()->GetSignedIntPropertyValue(Prop->ContainerPtrToValuePtr<void>(Container));
		return NeoLuaEnum::Detail::ShortName(Prop->GetEnum()->GetNameStringByValue(Value));
	}

	bool ParseEnumValue(const FEnumProperty* Prop, const FString& Name, int64& OutValue, FString& Error, const TCHAR* Key)
	{
		if (!Prop || !Prop->GetEnum())
		{
			Error = FString::Printf(TEXT("%s: enum property unavailable"), Key);
			return false;
		}
		if (!NeoLuaEnum::ParseRuntime(Prop->GetEnum(), Name, OutValue))
		{
			TArray<FString> Names;
			for (int32 Index = 0; Index < Prop->GetEnum()->NumEnums() - 1; ++Index)
			{
				if (Prop->GetEnum()->HasMetaData(TEXT("Hidden"), Index)) { continue; }
				Names.Add(NeoLuaEnum::Detail::ShortName(Prop->GetEnum()->GetNameStringByIndex(Index)));
			}
			Error = FString::Printf(TEXT("%s: unknown value '%s' (expected one of %s)"), Key, *Name, *FString::Join(Names, TEXT(", ")));
			return false;
		}
		return true;
	}

	void WriteEnumValue(const FEnumProperty* Prop, void* Container, int64 Value)
	{
		Prop->GetUnderlyingProperty()->SetIntPropertyValue(Prop->ContainerPtrToValuePtr<void>(Container), Value);
	}

	FString ReadCompilationState(const UObject* Asset)
	{
		const FEnumProperty* Prop = FindFProperty<FEnumProperty>(Asset->GetClass(), TEXT("CompilationState"));
		return Prop ? ReadEnumName(Prop, Asset) : FString(TEXT("Unknown"));
	}

	bool IsCompilationHealthy(const FString& State)
	{
		return State == TEXT("CompiledWithSuccess") || State == TEXT("CompiledWithWarnings");
	}

	// ---- content provider (asset) helpers -----------------------------------------------------
	// Returns the FInstancedStruct holding the TInstancedStruct<FUAFGraphFactoryAsset> handle of an
	// FUAFLayerAssetProvider, or null when the layer uses another content provider.
	FInstancedStruct* AssetHandleOf(const FStackView& Stack, UObject* Layer, FString* OutProviderName = nullptr)
	{
		FInstancedStruct* Content = Stack.LayerProps.ContentStruct(Layer);
		if (!Content || !Content->IsValid()) { return nullptr; }
		if (OutProviderName) { *OutProviderName = Content->GetScriptStruct()->GetName(); }
		if (Content->GetScriptStruct()->GetName() != AssetProviderStructName) { return nullptr; }
		FStructProperty* AssetDataProp = FindFProperty<FStructProperty>(Content->GetScriptStruct(), TEXT("AssetData"));
		return AssetDataProp ? AssetDataProp->ContainerPtrToValuePtr<FInstancedStruct>(Content->GetMutableMemory()) : nullptr;
	}

	UObject* ReadHandleObject(const FInstancedStruct* Handle)
	{
		if (!Handle || !Handle->IsValid()) { return nullptr; }
		UScriptStruct* AssetDataStruct = ResolveStructByPath(UAFAssetDataStructPath);
		if (!AssetDataStruct || !Handle->GetScriptStruct()->IsChildOf(AssetDataStruct)) { return nullptr; }
		// Virtual call through the FUAFAssetData vtable; the derived struct type is not linked.
		const FUAFAssetData* Data = reinterpret_cast<const FUAFAssetData*>(Handle->GetMemory());
		TArray<const UObject*> Refs;
		Data->GetObjectReferences(Refs);
		return Refs.Num() > 0 ? const_cast<UObject*>(Refs[0]) : nullptr;
	}

	UObject* ReadLayerAsset(const FStackView& Stack, UObject* Layer)
	{
		return ReadHandleObject(AssetHandleOf(Stack, Layer));
	}

	bool IsSupportedLayerContentClass(const UClass* Class)
	{
		const TArray<UClass*> Registered = UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset>();
		for (UClass* Allowed : Registered)
		{
			if (Allowed && Class->IsChildOf(Allowed)) { return true; }
		}
		return false;
	}

	FString SupportedLayerContentClassNames()
	{
		TArray<FString> Names;
		for (UClass* Allowed : UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset>())
		{
			if (Allowed) { Names.Add(Allowed->GetName()); }
		}
		return FString::Join(Names, TEXT(", "));
	}

	// ---- layer lookup -------------------------------------------------------------------------
	struct FLayerRef
	{
		UObject* Layer = nullptr;
		int32 Index = INDEX_NONE;   // engine convention, base layer = 0
		FName Name = NAME_None;
		bool bByIndex = false;
	};

	// layer: integer index (base = 0, first layer = 1) or string name. Base layer refused unless bAllowBase.
	bool ResolveLayerSelector(const FStackView& Stack, const sol::object& Selector, bool bAllowBase, FLayerRef& Out, FString& Error, FString& Status)
	{
		const TArray<UObject*> All = Stack.AllLayers();
		if (Selector.is<double>())
		{
			const double Raw = Selector.as<double>();
			if (!FMath::IsFinite(Raw) || Raw != FMath::FloorToDouble(Raw))
			{
				Status = TEXT("invalid_request");
				Error = TEXT("layer index must be an integer (base layer = 0, first layer = 1)");
				return false;
			}
			const int32 Index = static_cast<int32>(Raw);
			if (Index < 0 || Index >= All.Num() || !All[Index])
			{
				Status = TEXT("unknown_layer");
				Error = FString::Printf(TEXT("layer index %d is out of range (stack has %d layers including the base layer at index 0)"), Index, All.Num());
				return false;
			}
			if (Index == 0 && !bAllowBase)
			{
				Status = TEXT("base_layer");
				Error = TEXT("index 0 is the base layer: it has no blend provider, cannot be removed and never receives runtime layer events");
				return false;
			}
			Out.Layer = All[Index];
			Out.Index = Index;
			Out.Name = Stack.LayerProps.GetName(Out.Layer);
			Out.bByIndex = true;
			return true;
		}
		if (Selector.is<std::string>())
		{
			const FString Name = NeoLuaStr::ToFString(Selector.as<std::string>());
			if (Name.IsEmpty())
			{
				Status = TEXT("invalid_request");
				Error = TEXT("layer name must not be empty");
				return false;
			}
			for (int32 Index = 0; Index < All.Num(); ++Index)
			{
				if (!All[Index]) { continue; }
				if (Stack.LayerProps.GetName(All[Index]) == FName(*Name))
				{
					if (Index == 0 && !bAllowBase)
					{
						Status = TEXT("base_layer");
						Error = FString::Printf(TEXT("'%s' is the base layer: it has no blend provider, cannot be removed and never receives runtime layer events"), *Name);
						return false;
					}
					Out.Layer = All[Index];
					Out.Index = Index;
					Out.Name = Stack.LayerProps.GetName(Out.Layer);
					Out.bByIndex = false;
					return true;
				}
			}
			TArray<FString> Known;
			for (UObject* Layer : All) { if (Layer) { Known.Add(Stack.LayerProps.GetName(Layer).ToString()); } }
			Status = TEXT("unknown_layer");
			Error = FString::Printf(TEXT("no layer named '%s' in %s (layers: %s)"), *Name, *Stack.Path(), *FString::Join(Known, TEXT(", ")));
			return false;
		}
		Status = TEXT("invalid_request");
		Error = TEXT("layer must be a name string or an integer index (base layer = 0, first layer = 1)");
		return false;
	}

	bool IsLayerNameUnique(const FStackView& Stack, FName Name, const UObject* Except)
	{
		if (Name.IsNone()) { return false; }
		for (UObject* Layer : Stack.AllLayers())
		{
			if (!Layer || Layer == Except) { continue; }
			if (Stack.LayerProps.GetName(Layer) == Name) { return false; }
		}
		return true;
	}

	// ---- info tables --------------------------------------------------------------------------
	sol::table BuildLayerTable(sol::state_view Lua, const FStackView& Stack, UObject* Layer, int32 Index)
	{
		sol::table T = Lua.create_table();
		T["index"] = Index;
		T["is_base"] = (Index == 0);
		if (!Layer)
		{
			T["name"] = "";
			T["missing"] = true;
			return T;
		}
		T["name"] = Str(Stack.LayerProps.GetName(Layer).ToString());
		T["class"] = Str(Layer->GetClass()->GetName());
		T["state"] = Str(ReadEnumName(Stack.LayerProps.State, Layer));

		FString ProviderName;
		FInstancedStruct* Handle = AssetHandleOf(Stack, Layer, &ProviderName);
		T["content_provider"] = Str(ProviderName);
		if (UObject* Asset = ReadHandleObject(Handle))
		{
			T["asset"] = Str(Asset->GetPathName());
			T["asset_class"] = Str(Asset->GetClass()->GetName());
		}

		FInstancedStruct* Blend = Stack.LayerProps.BlendStruct(Layer);
		const bool bHasBlend = Blend && Blend->IsValid();
		T["has_blend_provider"] = bHasBlend;
		if (bHasBlend)
		{
			const UScriptStruct* S = Blend->GetScriptStruct();
			const void* Mem = Blend->GetMemory();
			T["blend_provider"] = Str(S->GetName());
			if (const FBoolProperty* P = FindFProperty<FBoolProperty>(S, TEXT("bLayerEnabled"))) { T["enabled"] = P->GetPropertyValue_InContainer(Mem); }
			if (const FFloatProperty* P = FindFProperty<FFloatProperty>(S, TEXT("LayerWeight"))) { T["weight"] = P->GetPropertyValue_InContainer(Mem); }
			if (const FFloatProperty* P = FindFProperty<FFloatProperty>(S, TEXT("LayerBlendInTime"))) { T["blend_in_time"] = P->GetPropertyValue_InContainer(Mem); }
			if (const FFloatProperty* P = FindFProperty<FFloatProperty>(S, TEXT("LayerBlendOutTime"))) { T["blend_out_time"] = P->GetPropertyValue_InContainer(Mem); }
			if (const FEnumProperty* P = FindFProperty<FEnumProperty>(S, TEXT("BlendMode"))) { T["blend_mode"] = Str(ReadEnumName(P, Mem)); }
			if (const FEnumProperty* P = FindFProperty<FEnumProperty>(S, TEXT("BlendOption"))) { T["blend_option"] = Str(ReadEnumName(P, Mem)); }
			if (const FNameProperty* P = FindFProperty<FNameProperty>(S, TEXT("SetName"))) { T["set_name"] = Str(P->GetPropertyValue_InContainer(Mem).ToString()); }
			for (const TCHAR* ObjKey : { TEXT("BlendMask"), TEXT("BlendCurve"), TEXT("BlendProfile") })
			{
				if (const FObjectProperty* P = FindFProperty<FObjectProperty>(S, ObjKey))
				{
					if (UObject* Obj = P->GetObjectPropertyValue_InContainer(Mem))
					{
						const FString Key = FString(ObjKey) == TEXT("BlendMask") ? TEXT("blend_mask") : FString(ObjKey) == TEXT("BlendCurve") ? TEXT("blend_curve") : TEXT("blend_profile");
						T[Str(Key)] = Str(Obj->GetPathName());
					}
				}
			}
		}
		return T;
	}

	sol::table BuildInfoTable(sol::state_view Lua, const FStackView& Stack)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		Result["path"] = Str(Stack.Path());
		Result["package"] = Str(Stack.Asset->GetOutermost()->GetName());
		Result["class"] = Str(Stack.Asset->GetClass()->GetPathName());
		Result["editor_data_class"] = Str(Stack.EditorData->GetClass()->GetName());
		Result["compilation_state"] = Str(ReadCompilationState(Stack.Asset));
		Result["is_dirty"] = Stack.Asset->GetOutermost()->IsDirty();
		const TArray<UObject*> All = Stack.AllLayers();
		Result["num_layers"] = All.Num();
		Result["index_convention"] = "base layer = 0, first real layer = 1 (matches the runtime ByIndex verbs)";
		sol::table Layers = Lua.create_table();
		for (int32 Index = 0; Index < All.Num(); ++Index)
		{
			Layers[Index + 1] = BuildLayerTable(Lua, Stack, All[Index], Index);
		}
		Result["layers"] = Layers;
		return Result;
	}

	// ---- edit plan (validate before mutate) ---------------------------------------------------
	struct FLayerEditPlan
	{
		TOptional<FName> Name;
		TOptional<int64> State;
		TOptional<bool> Enabled;
		TOptional<float> Weight;
		TOptional<int64> BlendMode;
		TOptional<int64> BlendOption;
		TOptional<float> BlendInTime;
		TOptional<float> BlendOutTime;
		TOptional<FName> SetName;
		bool bSetAsset = false;
		UObject* AssetObject = nullptr;      // null with bSetAsset => clear
		TMap<FString, UObject*> ObjectFields; // BlendMask / BlendCurve / BlendProfile (null => clear)

		bool TouchesBlend() const
		{
			return Enabled.IsSet() || Weight.IsSet() || BlendMode.IsSet() || BlendOption.IsSet() || BlendInTime.IsSet() || BlendOutTime.IsSet() || SetName.IsSet() || ObjectFields.Num() > 0;
		}
		bool IsEmpty() const
		{
			return !Name.IsSet() && !State.IsSet() && !bSetAsset && !TouchesBlend();
		}
	};

	bool ReadFiniteNumber(const sol::object& Value, const TCHAR* Key, float& Out, FString& Error)
	{
		if (!Value.is<double>())
		{
			Error = FString::Printf(TEXT("%s must be a number"), Key);
			return false;
		}
		const double D = Value.as<double>();
		if (!FMath::IsFinite(D))
		{
			Error = FString::Printf(TEXT("%s must be finite"), Key);
			return false;
		}
		Out = static_cast<float>(D);
		return true;
	}

	bool ParseWeight(const sol::object& Value, float& Out, FString& Error)
	{
		if (!ReadFiniteNumber(Value, TEXT("weight"), Out, Error)) { return false; }
		if (Out < 0.0f || Out > 1.0f)
		{
			Error = FString::Printf(TEXT("weight %s is outside [0, 1] (the engine authoring clamp; the runtime does not clamp)"), *FString::SanitizeFloat(Out));
			return false;
		}
		return true;
	}

	// Parses the option table against the engine's property types (enum names are validated against
	// the live UEnum of FUAFDefaultBlendProvider / UUAFLayer), refusing the whole call on the first bad key.
	bool ParseLayerEditPlan(const FStackView& Stack, const sol::table& Opts, const FStackView* ForStack, FLayerEditPlan& Plan, FString& Error)
	{
		static const TSet<FString> Known = {
			TEXT("name"), TEXT("asset"), TEXT("state"), TEXT("enabled"), TEXT("weight"), TEXT("blend_mode"), TEXT("blend_option"),
			TEXT("blend_in_time"), TEXT("blend_out_time"), TEXT("set_name"), TEXT("blend_mask"), TEXT("blend_curve"), TEXT("blend_profile")
		};
		UClass* LayerClass = ResolveClassByPath(LayerClassPath);
		UObject* LayerCDO = LayerClass ? LayerClass->GetDefaultObject() : nullptr;
		FInstancedStruct* DefaultBlend = LayerCDO ? Stack.LayerProps.BlendStruct(LayerCDO) : nullptr;
		const UScriptStruct* BlendStruct = (DefaultBlend && DefaultBlend->IsValid()) ? DefaultBlend->GetScriptStruct() : nullptr;

		for (const auto& Pair : Opts)
		{
			if (!Pair.first.is<std::string>())
			{
				Error = TEXT("layer options must be keyed by name");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			const sol::object Value = Pair.second;
			if (!Known.Contains(Key))
			{
				Error = FString::Printf(TEXT("unknown layer option '%s' (known: name, asset, state, enabled, weight, blend_mode, blend_option, blend_in_time, blend_out_time, set_name, blend_mask, blend_curve, blend_profile)"), *Key);
				return false;
			}
			if (Key == TEXT("name"))
			{
				if (!Value.is<std::string>()) { Error = TEXT("name must be a string"); return false; }
				const FString Name = NeoLuaStr::ToFString(Value.as<std::string>()).TrimStartAndEnd();
				if (Name.IsEmpty() || Name == TEXT("None"))
				{
					Error = TEXT("name must be a non-empty layer name (the engine refuses NAME_None)");
					return false;
				}
				Plan.Name = FName(*Name);
			}
			else if (Key == TEXT("asset"))
			{
				if (Value.is<bool>() && !Value.as<bool>())
				{
					Plan.bSetAsset = true;
					Plan.AssetObject = nullptr;
				}
				else if (Value.is<std::string>())
				{
					const FString AssetPath = NeoLuaStr::ToFString(Value.as<std::string>());
					UObject* Asset = NeoLuaAsset::Resolve<UObject>(AssetPath);
					if (!Asset) { Asset = NeoLuaAsset::ResolveWithRegistry(AssetPath); }
					if (!Asset)
					{
						Error = FString::Printf(TEXT("asset not found: %s"), *AssetPath);
						return false;
					}
					if (!IsSupportedLayerContentClass(Asset->GetClass()))
					{
						Error = FString::Printf(TEXT("asset %s (%s) is not a UAF graph-factory asset; supported classes: %s"), *AssetPath, *Asset->GetClass()->GetName(), *SupportedLayerContentClassNames());
						return false;
					}
					if (ForStack && Asset == ForStack->Asset)
					{
						Error = TEXT("a layer stack cannot reference itself as layer content");
						return false;
					}
					Plan.bSetAsset = true;
					Plan.AssetObject = Asset;
				}
				else
				{
					Error = TEXT("asset must be an asset path string or false to clear");
					return false;
				}
			}
			else if (Key == TEXT("state"))
			{
				if (!Value.is<std::string>()) { Error = TEXT("state must be an enum name (Enabled, PreviewDisabled, Disabled)"); return false; }
				int64 EnumValue = 0;
				if (!ParseEnumValue(Stack.LayerProps.State, NeoLuaStr::ToFString(Value.as<std::string>()), EnumValue, Error, TEXT("state"))) { return false; }
				Plan.State = EnumValue;
			}
			else if (Key == TEXT("enabled"))
			{
				if (!Value.is<bool>()) { Error = TEXT("enabled must be a boolean"); return false; }
				Plan.Enabled = Value.as<bool>();
			}
			else if (Key == TEXT("weight"))
			{
				float W = 1.0f;
				if (!ParseWeight(Value, W, Error)) { return false; }
				Plan.Weight = W;
			}
			else if (Key == TEXT("blend_mode") || Key == TEXT("blend_option"))
			{
				if (!Value.is<std::string>()) { Error = FString::Printf(TEXT("%s must be an enum name"), *Key); return false; }
				const FEnumProperty* P = BlendStruct ? FindFProperty<FEnumProperty>(BlendStruct, Key == TEXT("blend_mode") ? TEXT("BlendMode") : TEXT("BlendOption")) : nullptr;
				int64 EnumValue = 0;
				if (!ParseEnumValue(P, NeoLuaStr::ToFString(Value.as<std::string>()), EnumValue, Error, *Key)) { return false; }
				if (Key == TEXT("blend_mode")) { Plan.BlendMode = EnumValue; } else { Plan.BlendOption = EnumValue; }
			}
			else if (Key == TEXT("blend_in_time") || Key == TEXT("blend_out_time"))
			{
				float Seconds = 0.0f;
				if (!ReadFiniteNumber(Value, *Key, Seconds, Error)) { return false; }
				if (Seconds < 0.0f)
				{
					Error = FString::Printf(TEXT("%s must be >= 0 seconds"), *Key);
					return false;
				}
				if (Key == TEXT("blend_in_time")) { Plan.BlendInTime = Seconds; } else { Plan.BlendOutTime = Seconds; }
			}
			else if (Key == TEXT("set_name"))
			{
				if (!Value.is<std::string>()) { Error = TEXT("set_name must be a string"); return false; }
				Plan.SetName = FName(*NeoLuaStr::ToFString(Value.as<std::string>()));
			}
			else // blend_mask / blend_curve / blend_profile
			{
				const FString PropName = Key == TEXT("blend_mask") ? TEXT("BlendMask") : Key == TEXT("blend_curve") ? TEXT("BlendCurve") : TEXT("BlendProfile");
				const FObjectProperty* P = BlendStruct ? FindFProperty<FObjectProperty>(BlendStruct, *PropName) : nullptr;
				if (!P)
				{
					Error = FString::Printf(TEXT("%s: the default blend provider has no %s property"), *Key, *PropName);
					return false;
				}
				if (Value.is<bool>() && !Value.as<bool>())
				{
					Plan.ObjectFields.Add(PropName, nullptr);
				}
				else if (Value.is<std::string>())
				{
					const FString AssetPath = NeoLuaStr::ToFString(Value.as<std::string>());
					UObject* Obj = NeoLuaAsset::Resolve<UObject>(AssetPath);
					if (!Obj)
					{
						Error = FString::Printf(TEXT("%s: asset not found: %s"), *Key, *AssetPath);
						return false;
					}
					if (!Obj->GetClass()->IsChildOf(P->PropertyClass))
					{
						Error = FString::Printf(TEXT("%s: %s is a %s, expected %s"), *Key, *AssetPath, *Obj->GetClass()->GetName(), *P->PropertyClass->GetName());
						return false;
					}
					Plan.ObjectFields.Add(PropName, Obj);
				}
				else
				{
					Error = FString::Printf(TEXT("%s must be an asset path string or false to clear"), *Key);
					return false;
				}
			}
		}
		return true;
	}

	// Writes a plan into a layer object. Returns false (without partial writes on the blend
	// provider) when the layer lacks a compatible provider. Used on a transient probe first.
	bool ApplyLayerEditPlan(const FStackView& Stack, UObject* Layer, const FLayerEditPlan& Plan, FString& Error, TArray<FProperty*>* OutTouched = nullptr)
	{
		auto Touched = [&](FProperty* P) { if (OutTouched) { OutTouched->AddUnique(P); } };

		if (Plan.TouchesBlend())
		{
			FInstancedStruct* Blend = Stack.LayerProps.BlendStruct(Layer);
			if (!Blend || !Blend->IsValid())
			{
				Error = TEXT("layer has no blend provider (the base layer has none); enabled/weight/blend_* cannot be set");
				return false;
			}
			if (Blend->GetScriptStruct()->GetName() != DefaultBlendProviderStructName)
			{
				Error = FString::Printf(TEXT("layer blend provider is %s; only UAFDefaultBlendProvider fields are supported"), *Blend->GetScriptStruct()->GetName());
				return false;
			}
			// Stage on a copy, then swap in.
			FInstancedStruct Staged = *Blend;
			const UScriptStruct* S = Staged.GetScriptStruct();
			void* Mem = Staged.GetMutableMemory();
			auto RequireFloat = [&](const TCHAR* Name, float Value) -> bool
			{
				FFloatProperty* P = FindFProperty<FFloatProperty>(S, Name);
				if (!P) { Error = FString::Printf(TEXT("reflection contract changed: %s missing on %s"), Name, *S->GetName()); return false; }
				P->SetPropertyValue_InContainer(Mem, Value);
				return true;
			};
			if (Plan.Enabled.IsSet())
			{
				FBoolProperty* P = FindFProperty<FBoolProperty>(S, TEXT("bLayerEnabled"));
				if (!P) { Error = TEXT("reflection contract changed: bLayerEnabled missing"); return false; }
				P->SetPropertyValue_InContainer(Mem, Plan.Enabled.GetValue());
			}
			if (Plan.Weight.IsSet() && !RequireFloat(TEXT("LayerWeight"), Plan.Weight.GetValue())) { return false; }
			if (Plan.BlendInTime.IsSet() && !RequireFloat(TEXT("LayerBlendInTime"), Plan.BlendInTime.GetValue())) { return false; }
			if (Plan.BlendOutTime.IsSet() && !RequireFloat(TEXT("LayerBlendOutTime"), Plan.BlendOutTime.GetValue())) { return false; }
			if (Plan.BlendMode.IsSet())
			{
				FEnumProperty* P = FindFProperty<FEnumProperty>(S, TEXT("BlendMode"));
				if (!P) { Error = TEXT("reflection contract changed: BlendMode missing"); return false; }
				WriteEnumValue(P, Mem, Plan.BlendMode.GetValue());
			}
			if (Plan.BlendOption.IsSet())
			{
				FEnumProperty* P = FindFProperty<FEnumProperty>(S, TEXT("BlendOption"));
				if (!P) { Error = TEXT("reflection contract changed: BlendOption missing"); return false; }
				WriteEnumValue(P, Mem, Plan.BlendOption.GetValue());
			}
			if (Plan.SetName.IsSet())
			{
				FNameProperty* P = FindFProperty<FNameProperty>(S, TEXT("SetName"));
				if (!P) { Error = TEXT("reflection contract changed: SetName missing"); return false; }
				P->SetPropertyValue_InContainer(Mem, Plan.SetName.GetValue());
			}
			for (const auto& Pair : Plan.ObjectFields)
			{
				FObjectProperty* P = FindFProperty<FObjectProperty>(S, *Pair.Key);
				if (!P) { Error = FString::Printf(TEXT("reflection contract changed: %s missing"), *Pair.Key); return false; }
				P->SetObjectPropertyValue_InContainer(Mem, Pair.Value);
			}
			*Blend = Staged;
			Touched(Stack.LayerProps.Blend);
		}

		if (Plan.bSetAsset)
		{
			FInstancedStruct* Handle = AssetHandleOf(Stack, Layer);
			if (!Handle)
			{
				Error = TEXT("layer content provider is not a UAFLayerAssetProvider; asset cannot be set");
				return false;
			}
			if (Plan.AssetObject)
			{
				// Mirrors FUAFLayerAssetProvider::SetLayerAsset (UAFLayerAssetProvider.cpp:103-124).
				TInstancedStruct<FUAFGraphFactoryAsset> Typed = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(Plan.AssetObject);
				if (!Typed.IsValid())
				{
					Error = FString::Printf(TEXT("UAF asset factory produced no graph asset data for %s"), *Plan.AssetObject->GetPathName());
					return false;
				}
				Handle->InitializeAs(Typed.GetScriptStruct(), Typed.GetMemory());
			}
			else
			{
				Handle->Reset();
			}
			Touched(Stack.LayerProps.Content);
		}

		if (Plan.State.IsSet())
		{
			WriteEnumValue(Stack.LayerProps.State, Layer, Plan.State.GetValue());
			Touched(Stack.LayerProps.State);
		}
		if (Plan.Name.IsSet())
		{
			Stack.LayerProps.SetName(Layer, Plan.Name.GetValue());
			Touched(Stack.LayerProps.Name);
		}
		return true;
	}

	// Engine-shaped notifications -------------------------------------------------------------
	// UUAFLayerStack_EditorData::PostEditChangeChainProperty(ValueSet on Layers[index]) runs the
	// details-panel add path: OnLayerAdded -> RenameLayer(GetUniqueNameForLayer) + BroadcastModified
	// (UAFLayerStack_EditorData.cpp:117-155). Other change types only refresh the layout.
	void NotifyLayersArrayChanged(const FStackView& Stack, EPropertyChangeType::Type ChangeType, int32 ArrayIndex)
	{
		FEditPropertyChain Chain;
		Chain.AddHead(Stack.LayersProperty);
		Chain.SetActivePropertyNode(Stack.LayersProperty);
		Chain.SetActiveMemberPropertyNode(Stack.LayersProperty);
		FPropertyChangedEvent Event(Stack.LayersProperty, ChangeType);
		Event.SetActiveMemberProperty(Stack.LayersProperty);
		TArray<TMap<FString, int32>> IndicesPerObject;
		IndicesPerObject.AddDefaulted();
		IndicesPerObject[0].Add(Stack.LayersProperty->GetName(), ArrayIndex);
		Event.SetArrayIndexPerObject(IndicesPerObject);
		Event.ObjectIteratorIndex = 0;
		FPropertyChangedChainEvent ChainEvent(Chain, Event);
		Stack.EditorData->PostEditChangeChainProperty(ChainEvent);
	}

	// UUAFLayer::PostEditChangeChainProperty validates renamed layers and rebroadcasts
	// (UAFLayer.cpp:85-118); names are pre-validated here so it never reverts.
	void NotifyLayerPropertyChanged(UObject* Layer, FProperty* MemberProperty)
	{
		FEditPropertyChain Chain;
		Chain.AddHead(MemberProperty);
		Chain.SetActivePropertyNode(MemberProperty);
		Chain.SetActiveMemberPropertyNode(MemberProperty);
		FPropertyChangedEvent Event(MemberProperty, EPropertyChangeType::ValueSet);
		Event.SetActiveMemberProperty(MemberProperty);
		FPropertyChangedChainEvent ChainEvent(Chain, Event);
		Layer->PostEditChangeChainProperty(ChainEvent);
	}

	// Standalone compile (no enclosing scope): RequestAssetCompilation opens and closes the outermost
	// FCompilationScope itself, so CompilationState is current when it returns.
	FString CompileStack(const FStackView& Stack)
	{
		UE::UAF::UncookedOnly::Compilation::RequestAssetCompilation(Stack.Asset);
		return ReadCompilationState(Stack.Asset);
	}

	// Edit notification + compile for the authoring verbs. The engine's own change handlers
	// (OnLayerAdded, UUAFLayer::PostEditChangeChainProperty) may request a recompile, and so do we;
	// inside one FCompilationScope both fold into a single RecompileVM when the scope closes
	// (RequestVMRecompilation only sets bVMRecompilationRequested while the bracket is open,
	// AnimNextRigVMAssetEditorData.cpp:258-268; DecrementVMRecompileBracket compiles at 1478-1489).
	// CompilationState is written by the outermost scope destructor (UAFCompilationScope.cpp:93,
	// 198-211), so the readback MUST happen after the block, never inside it.
	FString NotifyAndCompile(const FStackView& Stack, const FText& JobName, TFunctionRef<void()> Notify)
	{
		{
			UE::UAF::UncookedOnly::FCompilationScope CompileScope(JobName, Stack.Asset);
			Notify();
			UE::UAF::UncookedOnly::Compilation::RequestAssetCompilation(Stack.Asset);
		}
		return ReadCompilationState(Stack.Asset);
	}

	bool RequireNoPIE(FString& Error)
	{
		if (GEditor && GEditor->PlayWorld)
		{
			Error = TEXT("authoring verbs are refused while PIE is running; call playtest_stop() first");
			return false;
		}
		return true;
	}

	// ---------------------------------------------------------------------------------------
	// Authoring verbs
	// ---------------------------------------------------------------------------------------
	sol::table DoSupport(sol::state_view Lua)
	{
		sol::table Result = Lua.create_table();
		UClass* LayerStackClass = ResolveClassByPath(LayerStackClassPath);
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UAFLayering"));
		const bool bPluginEnabled = Plugin.IsValid() && Plugin->IsEnabled();
		const bool bAvailable = bPluginEnabled && LayerStackClass != nullptr;
		Result["ok"] = true;
		Result["available"] = bAvailable;
		Result["plugin_enabled"] = bPluginEnabled;
		Result["engine_version"] = Str(EngineVersionString());
		Result["reason"] = bAvailable ? "" : (!Plugin.IsValid() ? "UAFLayering plugin descriptor not found" : !bPluginEnabled ? "UAFLayering plugin is not enabled in this project" : "UAFLayerStack class did not load");
		Result["layer_stack_class"] = Str(LayerStackClassPath);
		Result["layer_content_classes"] = Str(SupportedLayerContentClassNames());
		Result["min_version"] = "5.8";
		return Result;
	}

	sol::table DoInfo(sol::state_view Lua, FLuaSessionData& Session, const std::string& Path)
	{
		FStackView Stack; FString Error;
		if (!ResolveStack(NeoLuaStr::ToFString(Path), Stack, Error))
		{
			return Fail(Lua, Session, TEXT("uaf_layerstack_info"), Error, TEXT("not_found"));
		}
		Session.Log(FString::Printf(TEXT("[OK] uaf_layerstack_info(\"%s\") -> %d layers, %s"), *Stack.Path(), Stack.AllLayers().Num(), *ReadCompilationState(Stack.Asset)));
		return BuildInfoTable(Lua, Stack);
	}

	sol::table DoCompile(sol::state_view Lua, FLuaSessionData& Session, const std::string& Path)
	{
		FStackView Stack; FString Error;
		if (!ResolveStack(NeoLuaStr::ToFString(Path), Stack, Error))
		{
			return Fail(Lua, Session, TEXT("uaf_layerstack_compile"), Error, TEXT("not_found"));
		}
		if (!RequireNoPIE(Error)) { return Fail(Lua, Session, TEXT("uaf_layerstack_compile"), Error, TEXT("pie_active")); }
		const FString State = CompileStack(Stack);
		sol::table Result = Lua.create_table();
		Result["ok"] = IsCompilationHealthy(State);
		Result["path"] = Str(Stack.Path());
		Result["compilation_state"] = Str(State);
		if (!IsCompilationHealthy(State))
		{
			Result["status"] = "compile_failed";
			Result["error"] = Str(FString::Printf(TEXT("compilation ended in state %s (see the Output Log / message log for the RigVM errors)"), *State));
		}
		Session.Log(FString::Printf(TEXT("[%s] uaf_layerstack_compile(\"%s\") -> %s"), IsCompilationHealthy(State) ? TEXT("OK") : TEXT("FAIL"), *Stack.Path(), *State));
		return Result;
	}

	sol::table DoAddLayer(sol::state_view Lua, FLuaSessionData& Session, const std::string& Path, sol::optional<sol::table> OptsIn)
	{
		const TCHAR* Verb = TEXT("uaf_layerstack_add_layer");
		FStackView Stack; FString Error;
		if (!ResolveStack(NeoLuaStr::ToFString(Path), Stack, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("not_found")); }
		if (!RequireNoPIE(Error)) { return Fail(Lua, Session, Verb, Error, TEXT("pie_active")); }
		if (!OptsIn.has_value()) { return Fail(Lua, Session, Verb, TEXT("options table required: {name=, asset=, weight?, enabled?, blend_mode?, blend_in_time?, blend_out_time?, state?}"), TEXT("invalid_request")); }
		sol::table Opts = OptsIn.value();

		FLayerEditPlan Plan;
		if (!ParseLayerEditPlan(Stack, Opts, &Stack, Plan, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("invalid_request")); }
		if (!Plan.Name.IsSet()) { return Fail(Lua, Session, Verb, TEXT("name is required"), TEXT("invalid_request")); }
		if (!Plan.bSetAsset || !Plan.AssetObject) { return Fail(Lua, Session, Verb, FString::Printf(TEXT("asset is required (an asset of one of: %s)"), *SupportedLayerContentClassNames()), TEXT("invalid_request")); }
		if (!IsLayerNameUnique(Stack, Plan.Name.GetValue(), nullptr))
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("layer name '%s' is already used in %s (names must be unique within a stack)"), *Plan.Name.GetValue().ToString(), *Stack.Path()), TEXT("duplicate_name"));
		}
		if (!Session.EnsureAssetEditable(Stack.Asset, TEXT("uaf_layerstack_add_layer")))
		{
			return Fail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("asset is not editable") : Session.EditAccessFailure, TEXT("not_editable"));
		}

		UClass* LayerClass = ResolveClassByPath(LayerClassPath);
		if (!LayerClass) { return Fail(Lua, Session, Verb, TEXT("UAFLayer class unavailable"), TEXT("unsupported")); }

		// Stage every write on a transient probe first: a bad key never leaves a partial layer.
		{
			UObject* Probe = NewObject<UObject>(GetTransientPackage(), LayerClass, NAME_None, RF_Transient);
			if (!Probe || !ApplyLayerEditPlan(Stack, Probe, Plan, Error))
			{
				if (Probe) { Probe->MarkAsGarbage(); }
				return Fail(Lua, Session, Verb, Error.IsEmpty() ? TEXT("failed to stage the new layer") : Error, TEXT("invalid_request"));
			}
			Probe->MarkAsGarbage();
		}

		FNeoOwnedScopedTransaction Tx(LOCTEXT("AddLayer", "NeoStack: Add UAF Layer"));
		Stack.EditorData->Modify();
		UObject* NewLayer = NewObject<UObject>(Stack.EditorData, LayerClass, NAME_None, RF_Transactional);
		if (!NewLayer)
		{
			Tx.CancelIfOwned();
			return Fail(Lua, Session, Verb, TEXT("NewObject(UAFLayer) failed"), TEXT("error"));
		}
		if (!ApplyLayerEditPlan(Stack, NewLayer, Plan, Error))
		{
			NewLayer->MarkAsGarbage();
			Tx.CancelIfOwned();
			return Fail(Lua, Session, Verb, Error, TEXT("error"));
		}
		int32 NewIndex = INDEX_NONE;
		int32 ArrayIndex = INDEX_NONE;
		{
			FScriptArrayHelper Helper(Stack.LayersProperty, Stack.LayersProperty->ContainerPtrToValuePtr<void>(Stack.EditorData));
			ArrayIndex = Helper.AddValue();
			CastField<FObjectProperty>(Stack.LayersProperty->Inner)->SetObjectPropertyValue(Helper.GetRawPtr(ArrayIndex), NewLayer);
			NewIndex = ArrayIndex + 1; // engine convention: base layer occupies 0
		}
		// One compile scope around the engine notification and our request; state read after it closes.
		const FString State = NotifyAndCompile(Stack, LOCTEXT("AddLayerCompile", "NeoStack: Add UAF Layer"), [&]()
		{
			NotifyLayersArrayChanged(Stack, EPropertyChangeType::ValueSet, ArrayIndex);
		});
		const FName FinalName = Stack.LayerProps.GetName(NewLayer);

		sol::table Result = Lua.create_table();
		Result["ok"] = IsCompilationHealthy(State);
		Result["path"] = Str(Stack.Path());
		Result["index"] = NewIndex;
		Result["name"] = Str(FinalName.ToString());
		Result["compilation_state"] = Str(State);
		Result["layer"] = BuildLayerTable(Lua, Stack, NewLayer, NewIndex);
		if (!IsCompilationHealthy(State))
		{
			Result["status"] = "compile_failed";
			Result["error"] = Str(FString::Printf(TEXT("layer added but the stack compiled with state %s"), *State));
		}
		Session.Log(FString::Printf(TEXT("[%s] uaf_layerstack_add_layer(\"%s\", name=%s, asset=%s) -> index %d, %s"), IsCompilationHealthy(State) ? TEXT("OK") : TEXT("WARN"), *Stack.Path(), *FinalName.ToString(), *Plan.AssetObject->GetPathName(), NewIndex, *State));
		return Result;
	}

	sol::table DoConfigureLayer(sol::state_view Lua, FLuaSessionData& Session, const std::string& Path, sol::object LayerSelector, sol::optional<sol::table> OptsIn)
	{
		const TCHAR* Verb = TEXT("uaf_layerstack_configure_layer");
		FStackView Stack; FString Error; FString Status;
		if (!ResolveStack(NeoLuaStr::ToFString(Path), Stack, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("not_found")); }
		if (!RequireNoPIE(Error)) { return Fail(Lua, Session, Verb, Error, TEXT("pie_active")); }
		if (!OptsIn.has_value()) { return Fail(Lua, Session, Verb, TEXT("options table required"), TEXT("invalid_request")); }
		FLayerRef Ref;
		if (!ResolveLayerSelector(Stack, LayerSelector, /*bAllowBase*/true, Ref, Error, Status)) { return Fail(Lua, Session, Verb, Error, *Status); }

		FLayerEditPlan Plan;
		if (!ParseLayerEditPlan(Stack, OptsIn.value(), &Stack, Plan, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("invalid_request")); }
		if (Plan.IsEmpty()) { return Fail(Lua, Session, Verb, TEXT("no layer options given"), TEXT("invalid_request")); }
		if (Ref.Index == 0 && (Plan.TouchesBlend() || Plan.State.IsSet()))
		{
			return Fail(Lua, Session, Verb, TEXT("the base layer has no blend provider and is always enabled: only name and asset can be configured on it"), TEXT("base_layer"));
		}
		if (Plan.Name.IsSet() && !IsLayerNameUnique(Stack, Plan.Name.GetValue(), Ref.Layer))
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("layer name '%s' is already used in %s"), *Plan.Name.GetValue().ToString(), *Stack.Path()), TEXT("duplicate_name"));
		}
		if (!Session.EnsureAssetEditable(Stack.Asset, TEXT("uaf_layerstack_configure_layer")))
		{
			return Fail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("asset is not editable") : Session.EditAccessFailure, TEXT("not_editable"));
		}

		// Probe of the same class: validates provider compatibility without touching the real layer.
		{
			UObject* Probe = NewObject<UObject>(GetTransientPackage(), Ref.Layer->GetClass(), NAME_None, RF_Transient);
			// Copy the live provider structs so the probe reflects this layer's provider types.
			if (Probe)
			{
				*Stack.LayerProps.BlendStruct(Probe) = *Stack.LayerProps.BlendStruct(Ref.Layer);
				*Stack.LayerProps.ContentStruct(Probe) = *Stack.LayerProps.ContentStruct(Ref.Layer);
			}
			if (!Probe || !ApplyLayerEditPlan(Stack, Probe, Plan, Error))
			{
				if (Probe) { Probe->MarkAsGarbage(); }
				return Fail(Lua, Session, Verb, Error.IsEmpty() ? TEXT("failed to stage the layer edit") : Error, TEXT("invalid_request"));
			}
			Probe->MarkAsGarbage();
		}

		FNeoOwnedScopedTransaction Tx(LOCTEXT("ConfigureLayer", "NeoStack: Configure UAF Layer"));
		Stack.EditorData->Modify();
		// Layers made by the engine UI carry no RF_Transactional; set it so Modify records them.
		Ref.Layer->SetFlags(RF_Transactional);
		Ref.Layer->Modify();
		TArray<FProperty*> Touched;
		for (FProperty* P : { (FProperty*)Stack.LayerProps.Name, (FProperty*)Stack.LayerProps.State, (FProperty*)Stack.LayerProps.Content, (FProperty*)Stack.LayerProps.Blend })
		{
			Ref.Layer->PreEditChange(P);
		}
		if (!ApplyLayerEditPlan(Stack, Ref.Layer, Plan, Error, &Touched))
		{
			Tx.CancelIfOwned();
			return Fail(Lua, Session, Verb, Error, TEXT("error"));
		}
		// One compile scope around the per-property notifications and our request; state read after it closes.
		const FString State = NotifyAndCompile(Stack, LOCTEXT("ConfigureLayerCompile", "NeoStack: Configure UAF Layer"), [&]()
		{
			for (FProperty* P : Touched)
			{
				NotifyLayerPropertyChanged(Ref.Layer, P);
			}
		});

		sol::table Result = Lua.create_table();
		Result["ok"] = IsCompilationHealthy(State);
		Result["path"] = Str(Stack.Path());
		Result["index"] = Ref.Index;
		Result["name"] = Str(Stack.LayerProps.GetName(Ref.Layer).ToString());
		Result["changed"] = Touched.Num();
		Result["compilation_state"] = Str(State);
		Result["layer"] = BuildLayerTable(Lua, Stack, Ref.Layer, Ref.Index);
		if (Plan.State.IsSet())
		{
			Result["note"] = "layers whose state is Disabled are omitted from the compiled graph; runtime enable cannot revive them (UAFLayerStack_EditorData.cpp:85-88)";
		}
		if (!IsCompilationHealthy(State))
		{
			Result["status"] = "compile_failed";
			Result["error"] = Str(FString::Printf(TEXT("layer configured but the stack compiled with state %s"), *State));
		}
		Session.Log(FString::Printf(TEXT("[%s] uaf_layerstack_configure_layer(\"%s\", %d) -> %d properties, %s"), IsCompilationHealthy(State) ? TEXT("OK") : TEXT("WARN"), *Stack.Path(), Ref.Index, Touched.Num(), *State));
		return Result;
	}

	sol::table DoRemoveLayer(sol::state_view Lua, FLuaSessionData& Session, const std::string& Path, sol::object LayerSelector)
	{
		const TCHAR* Verb = TEXT("uaf_layerstack_remove_layer");
		FStackView Stack; FString Error; FString Status;
		if (!ResolveStack(NeoLuaStr::ToFString(Path), Stack, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("not_found")); }
		if (!RequireNoPIE(Error)) { return Fail(Lua, Session, Verb, Error, TEXT("pie_active")); }
		FLayerRef Ref;
		if (!ResolveLayerSelector(Stack, LayerSelector, /*bAllowBase*/false, Ref, Error, Status)) { return Fail(Lua, Session, Verb, Error, *Status); }
		if (!Session.EnsureAssetEditable(Stack.Asset, TEXT("uaf_layerstack_remove_layer")))
		{
			return Fail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? TEXT("asset is not editable") : Session.EditAccessFailure, TEXT("not_editable"));
		}

		const FName RemovedName = Ref.Name;
		FNeoOwnedScopedTransaction Tx(LOCTEXT("RemoveLayer", "NeoStack: Remove UAF Layer"));
		Stack.EditorData->Modify();
		const int32 ArrayIndex = Ref.Index - 1;
		{
			FScriptArrayHelper Helper(Stack.LayersProperty, Stack.LayersProperty->ContainerPtrToValuePtr<void>(Stack.EditorData));
			if (!Helper.IsValidIndex(ArrayIndex))
			{
				Tx.CancelIfOwned();
				return Fail(Lua, Session, Verb, TEXT("layer index no longer valid"), TEXT("error"));
			}
			Helper.RemoveValues(ArrayIndex, 1);
		}
		// One compile scope around the engine notification and our request; state read after it closes.
		const FString State = NotifyAndCompile(Stack, LOCTEXT("RemoveLayerCompile", "NeoStack: Remove UAF Layer"), [&]()
		{
			NotifyLayersArrayChanged(Stack, EPropertyChangeType::ArrayRemove, ArrayIndex);
		});

		sol::table Result = Lua.create_table();
		Result["ok"] = IsCompilationHealthy(State);
		Result["path"] = Str(Stack.Path());
		Result["removed"] = Str(RemovedName.ToString());
		Result["removed_index"] = Ref.Index;
		Result["num_layers"] = Stack.AllLayers().Num();
		Result["compilation_state"] = Str(State);
		if (!IsCompilationHealthy(State))
		{
			Result["status"] = "compile_failed";
			Result["error"] = Str(FString::Printf(TEXT("layer removed but the stack compiled with state %s"), *State));
		}
		Session.Log(FString::Printf(TEXT("[%s] uaf_layerstack_remove_layer(\"%s\", %s) -> %d layers, %s"), IsCompilationHealthy(State) ? TEXT("OK") : TEXT("WARN"), *Stack.Path(), *RemovedName.ToString(), Stack.AllLayers().Num(), *State));
		return Result;
	}

	// ---------------------------------------------------------------------------------------
	// Component binding (editor world)
	// ---------------------------------------------------------------------------------------
	UWorld* EditorWorld() { return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr; }

	UObject* ReadComponentStackAsset(const UUAFComponent* Component)
	{
		TConstStructView<FUAFSystemFactoryAsset> View = Component->GetAssetData();
		if (!View.IsValid()) { return nullptr; }
		TArray<const UObject*> Refs;
		View.Get().GetObjectReferences(Refs);
		for (const UObject* Ref : Refs)
		{
			if (Ref && IsLayerStackClass(Ref->GetClass())) { return const_cast<UObject*>(Ref); }
		}
		return Refs.Num() > 0 ? const_cast<UObject*>(Refs[0]) : nullptr;
	}

	sol::table DoBindComponent(sol::state_view Lua, FLuaSessionData& Session, const std::string& ActorId, sol::optional<sol::table> OptsIn)
	{
		const TCHAR* Verb = TEXT("uaf_layerstack_bind_component");
		FString Error;
		UWorld* World = EditorWorld();
		if (!World) { return Fail(Lua, Session, Verb, TEXT("no editor world"), TEXT("no_world")); }
		if (!RequireNoPIE(Error)) { return Fail(Lua, Session, Verb, Error, TEXT("pie_active")); }
		if (!OptsIn.has_value()) { return Fail(Lua, Session, Verb, TEXT("options table required: {layer_stack=path, component?=name, mesh?=skeletal mesh path, init_method?=enum, output_component?=name}"), TEXT("invalid_request")); }
		sol::table Opts = OptsIn.value();
		static const TSet<FString> Known = { TEXT("layer_stack"), TEXT("component"), TEXT("mesh"), TEXT("init_method"), TEXT("output_component") };
		for (const auto& Pair : Opts)
		{
			if (!Pair.first.is<std::string>() || !Known.Contains(NeoLuaStr::ToFString(Pair.first.as<std::string>())))
			{
				return Fail(Lua, Session, Verb, TEXT("unknown option (known: layer_stack, component, mesh, init_method, output_component)"), TEXT("invalid_request"));
			}
		}

		AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, NeoLuaStr::ToFString(ActorId));
		if (!Actor) { return Fail(Lua, Session, Verb, FString::Printf(TEXT("actor not found in the editor world: %s"), UTF8_TO_TCHAR(ActorId.c_str())), TEXT("actor_not_found")); }

		FStackView Stack;
		if (!ResolveStack(NeoLuaStr::ToFString(Opts.get_or("layer_stack", std::string())), Stack, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("not_found")); }
		const FString StackState = ReadCompilationState(Stack.Asset);
		if (!IsCompilationHealthy(StackState))
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("layer stack %s is in compilation state %s; call uaf_layerstack_compile first"), *Stack.Path(), *StackState), TEXT("compile_failed"));
		}

		// Skeletal mesh output: UUAFComponent writes to OutputComponent or the actor's first
		// USkeletalMeshComponent (AnimNextComponent.cpp DetermineSkeletalMeshComponent).
		USkeletalMesh* Mesh = nullptr;
		if (const sol::object MeshObj = Opts["mesh"]; MeshObj.valid() && MeshObj != sol::lua_nil)
		{
			if (!MeshObj.is<std::string>()) { return Fail(Lua, Session, Verb, TEXT("mesh must be a skeletal mesh asset path"), TEXT("invalid_request")); }
			const FString MeshPath = NeoLuaStr::ToFString(MeshObj.as<std::string>());
			Mesh = NeoLuaAsset::Resolve<USkeletalMesh>(MeshPath);
			if (!Mesh) { return Fail(Lua, Session, Verb, FString::Printf(TEXT("skeletal mesh not found: %s"), *MeshPath), TEXT("not_found")); }
		}
		USkeletalMeshComponent* SkelComp = Actor->FindComponentByClass<USkeletalMeshComponent>();
		if (!SkelComp && !Mesh)
		{
			return Fail(Lua, Session, Verb, TEXT("actor has no SkeletalMeshComponent; pass mesh=<skeletal mesh path> to create one"), TEXT("no_skeletal_mesh"));
		}

		// Init method (default InitializeAndPauseInEditor keeps editor-world systems paused; PIE ticks).
		FEnumProperty* InitMethodProp = FindFProperty<FEnumProperty>(UUAFComponent::StaticClass(), TEXT("InitMethod"));
		TOptional<int64> InitMethodValue;
		if (const sol::object InitObj = Opts["init_method"]; InitObj.valid() && InitObj != sol::lua_nil)
		{
			if (!InitObj.is<std::string>()) { return Fail(Lua, Session, Verb, TEXT("init_method must be an enum name (None, InitializeAndPause, InitializeAndPauseInEditor, InitializeAndRun)"), TEXT("invalid_request")); }
			int64 V = 0;
			if (!ParseEnumValue(InitMethodProp, NeoLuaStr::ToFString(InitObj.as<std::string>()), V, Error, TEXT("init_method"))) { return Fail(Lua, Session, Verb, Error, TEXT("invalid_request")); }
			InitMethodValue = V;
		}
		FString OutputComponentName;
		if (const sol::object OutObj = Opts["output_component"]; OutObj.valid() && OutObj != sol::lua_nil)
		{
			if (!OutObj.is<std::string>()) { return Fail(Lua, Session, Verb, TEXT("output_component must be a component name"), TEXT("invalid_request")); }
			OutputComponentName = NeoLuaStr::ToFString(OutObj.as<std::string>());
		}

		// UAF component: named, else the unique existing one, else created.
		UUAFComponent* Component = nullptr;
		const FString ComponentName = NeoLuaStr::ToFString(Opts.get_or("component", std::string()));
		TArray<UUAFComponent*> Existing;
		Actor->GetComponents<UUAFComponent>(Existing);
		if (!ComponentName.IsEmpty())
		{
			for (UUAFComponent* C : Existing) { if (C->GetName() == ComponentName) { Component = C; break; } }
			if (!Component) { return Fail(Lua, Session, Verb, FString::Printf(TEXT("no UAFComponent named '%s' on %s"), *ComponentName, *Actor->GetName()), TEXT("component_not_found")); }
		}
		else if (Existing.Num() > 1)
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("%s has %d UAFComponents; pass component=<name>"), *Actor->GetName(), Existing.Num()), TEXT("component_ambiguous"));
		}
		else if (Existing.Num() == 1)
		{
			Component = Existing[0];
		}

		TInstancedStruct<FUAFSystemFactoryAsset> SystemAsset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFSystemFactoryAsset>(Stack.Asset);
		if (!SystemAsset.IsValid())
		{
			return Fail(Lua, Session, Verb, TEXT("UAF asset factory produced no system asset data for the layer stack (UAFAnimGraph module not registered?)"), TEXT("unsupported"));
		}

		FNeoOwnedScopedTransaction Tx(LOCTEXT("BindComponent", "NeoStack: Bind UAF Layer Stack"));
		Actor->Modify();
		bool bCreatedSkel = false;
		bool bCreatedComponent = false;
		if (!SkelComp)
		{
			SkelComp = NewObject<USkeletalMeshComponent>(Actor, MakeUniqueObjectName(Actor, USkeletalMeshComponent::StaticClass(), TEXT("UAFSkeletalMesh")), RF_Transactional);
			if (USceneComponent* Root = Actor->GetRootComponent())
			{
				SkelComp->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
			}
			else
			{
				Actor->SetRootComponent(SkelComp);
			}
			SkelComp->SetSkeletalMeshAsset(Mesh);
			SkelComp->RegisterComponent();
			Actor->AddInstanceComponent(SkelComp);
			bCreatedSkel = true;
		}
		else if (Mesh)
		{
			SkelComp->Modify();
			SkelComp->SetSkeletalMeshAsset(Mesh);
		}
		// UAF writes the evaluated pose only when the target skeletal mesh component is not
		// running its own animation (RigUnit_AnimNextWriteSkeletalMeshComponentPose.cpp:65-67
		// refuses with "bEnableAnimation is true"); the bound mesh becomes UAF-driven.
		if (SkelComp && SkelComp->bEnableAnimation)
		{
			SkelComp->Modify();
			SkelComp->bEnableAnimation = false;
		}
		if (!Component)
		{
			Component = NewObject<UUAFComponent>(Actor, MakeUniqueObjectName(Actor, UUAFComponent::StaticClass(), TEXT("UAFComponent")), RF_Transactional);
			Actor->AddInstanceComponent(Component);
			bCreatedComponent = true;
		}
		Component->SetFlags(RF_Transactional);
		Component->Modify();
		// SetAsset is only legal while unregistered (AnimNextComponent.cpp:660-666).
		const bool bWasRegistered = Component->IsRegistered();
		if (bWasRegistered) { Component->UnregisterComponent(); }
		Component->SetAsset(MoveTemp(SystemAsset));
		if (InitMethodValue.IsSet() && InitMethodProp)
		{
			WriteEnumValue(InitMethodProp, Component, InitMethodValue.GetValue());
		}
		if (!OutputComponentName.IsEmpty())
		{
			if (FStructProperty* OutProp = FindFProperty<FStructProperty>(UUAFComponent::StaticClass(), TEXT("OutputComponent")))
			{
				if (FNameProperty* NameProp = FindFProperty<FNameProperty>(OutProp->Struct, TEXT("ComponentProperty")))
				{
					NameProp->SetPropertyValue_InContainer(OutProp->ContainerPtrToValuePtr<void>(Component), FName(*OutputComponentName));
				}
			}
		}
		// RegisterComponent -> OnRegister -> AllocateSystem picks up AssetData, InitMethod and
		// OutputComponent (AnimNextComponent.cpp:26-58). The Unregister/SetAsset/Register bracket IS
		// the system re-creation; UUAFComponent has no PostEditChangeProperty override and
		// UActorComponent::ConsolidatedPostEditChange only tears down a reregister context that
		// PreEditChange created, so a lone PostEditChangeProperty here would be a no-op (not called).
		Component->RegisterComponent();
		Actor->MarkPackageDirty();

		UObject* BoundAsset = ReadComponentStackAsset(Component);
		const FString InitMethodName = InitMethodProp ? ReadEnumName(InitMethodProp, Component) : FString();
		sol::table Result = Lua.create_table();
		Result["ok"] = (BoundAsset == Stack.Asset);
		Result["actor"] = Str(Actor->GetName());
		Result["actor_label"] = Str(Actor->GetActorLabel(false));
		Result["component"] = Str(Component->GetName());
		Result["created_component"] = bCreatedComponent;
		Result["skeletal_mesh_component"] = Str(SkelComp->GetName());
		Result["created_skeletal_mesh_component"] = bCreatedSkel;
		Result["layer_stack"] = Str(Stack.Path());
		Result["init_method"] = Str(InitMethodName);
		Result["system_valid"] = Component->GetSystemReference().IsValid();
		if (BoundAsset != Stack.Asset)
		{
			Result["status"] = "error";
			Result["error"] = "component asset data did not read back the layer stack";
		}
		Session.Log(FString::Printf(TEXT("[%s] uaf_layerstack_bind_component(\"%s\") -> %s <- %s (%s)"), BoundAsset == Stack.Asset ? TEXT("OK") : TEXT("FAIL"), *Actor->GetName(), *Component->GetName(), *Stack.Path(), *InitMethodName));
		return Result;
	}

	// ---------------------------------------------------------------------------------------
	// Runtime targets (PIE by default, world='editor' opt-in)
	// ---------------------------------------------------------------------------------------
	struct FRuntimeTarget
	{
		UWorld* World = nullptr;
		int32 PIEInstance = INDEX_NONE;
		bool bEditorWorld = false;
		AActor* Actor = nullptr;
		UUAFComponent* Component = nullptr;
		USkeletalMeshComponent* SkeletalMesh = nullptr;
	};

	// target: string (actor name or label) or {actor=|label=, component?=, pie_instance?=, world?='pie'|'editor'}
	bool ResolveRuntimeTarget(sol::state_view Lua, const sol::object& TargetObj, bool bNeedUAFComponent, FRuntimeTarget& Out, sol::table& Failure, FLuaSessionData& Session, const TCHAR* Verb)
	{
		FString ActorSelector, LabelSelector, ComponentSelector, WorldMode = TEXT("pie");
		TOptional<int32> PIEInstance;
		if (TargetObj.is<std::string>())
		{
			LabelSelector = NeoLuaStr::ToFString(TargetObj.as<std::string>());
		}
		else if (TargetObj.is<sol::table>())
		{
			sol::table T = TargetObj.as<sol::table>();
			ActorSelector = NeoLuaStr::ToFString(T.get_or("actor", std::string()));
			LabelSelector = NeoLuaStr::ToFString(T.get_or("label", std::string()));
			ComponentSelector = NeoLuaStr::ToFString(T.get_or("component", std::string()));
			WorldMode = NeoLuaStr::ToFString(T.get_or("world", std::string("pie"))).ToLower();
			if (const sol::object PIEObj = T["pie_instance"]; PIEObj.valid() && PIEObj != sol::lua_nil)
			{
				if (!PIEObj.is<double>() || PIEObj.as<double>() < 0 || PIEObj.as<double>() != FMath::FloorToDouble(PIEObj.as<double>()))
				{
					Failure = Fail(Lua, Session, Verb, TEXT("pie_instance must be a non-negative integer"), TEXT("invalid_request"));
					return false;
				}
				PIEInstance = static_cast<int32>(PIEObj.as<double>());
			}
		}
		else
		{
			Failure = Fail(Lua, Session, Verb, TEXT("target must be an actor label string or {actor=|label=, component?=, pie_instance?=, world?='pie'|'editor'}"), TEXT("invalid_request"));
			return false;
		}
		if (ActorSelector.IsEmpty() && LabelSelector.IsEmpty())
		{
			Failure = Fail(Lua, Session, Verb, TEXT("target requires actor or label"), TEXT("invalid_request"));
			return false;
		}
		if (WorldMode != TEXT("pie") && WorldMode != TEXT("editor"))
		{
			Failure = Fail(Lua, Session, Verb, TEXT("world must be 'pie' or 'editor'"), TEXT("invalid_request"));
			return false;
		}

		if (WorldMode == TEXT("editor"))
		{
			Out.World = EditorWorld();
			Out.bEditorWorld = true;
			if (!Out.World)
			{
				Failure = Fail(Lua, Session, Verb, TEXT("no editor world"), TEXT("no_world"));
				return false;
			}
		}
		else
		{
			FWorldContext* Context = UE::NeoStack::Playtest::ResolvePIEWorldContext(PIEInstance);
			Out.World = Context ? Context->World() : nullptr;
			if (!Out.World || !GUnrealEd || !GUnrealEd->IsPlayingSessionInEditor())
			{
				Failure = Fail(Lua, Session, Verb, PIEInstance.IsSet()
					? FString::Printf(TEXT("No active PIE world found for pie_instance %d."), PIEInstance.GetValue())
					: FString(TEXT("No active Play In Editor session. Call playtest_start() first.")), TEXT("no_pie"));
				return false;
			}
			Out.PIEInstance = Context->PIEInstance;
		}

		TArray<AActor*> Matches;
		for (TActorIterator<AActor> It(Out.World); It; ++It)
		{
			AActor* Actor = *It;
			if (!IsValid(Actor)) { continue; }
			const bool bActorMatches = ActorSelector.IsEmpty()
				|| Actor->GetName().Equals(ActorSelector, ESearchCase::CaseSensitive)
				|| Actor->GetPathName().Equals(ActorSelector, ESearchCase::CaseSensitive);
			const bool bLabelMatches = LabelSelector.IsEmpty()
				|| Actor->GetActorLabel(false).Equals(LabelSelector, ESearchCase::IgnoreCase)
				|| Actor->GetName().Equals(LabelSelector, ESearchCase::IgnoreCase);
			if (bActorMatches && bLabelMatches) { Matches.Add(Actor); }
		}
		Matches.Sort([](const AActor& A, const AActor& B) { return A.GetPathName() < B.GetPathName(); });
		if (Matches.Num() != 1)
		{
			Failure = Fail(Lua, Session, Verb, FString::Printf(TEXT("actor selector matched %d actors; expected exactly one"), Matches.Num()), Matches.IsEmpty() ? TEXT("actor_not_found") : TEXT("actor_ambiguous"));
			Failure["match_count"] = Matches.Num();
			return false;
		}
		Out.Actor = Matches[0];
		Out.SkeletalMesh = Out.Actor->FindComponentByClass<USkeletalMeshComponent>();

		if (bNeedUAFComponent)
		{
			TArray<UUAFComponent*> Components;
			Out.Actor->GetComponents<UUAFComponent>(Components);
			TArray<UUAFComponent*> Selected;
			for (UUAFComponent* C : Components)
			{
				if (ComponentSelector.IsEmpty() || C->GetName().Equals(ComponentSelector, ESearchCase::CaseSensitive) || C->GetPathName().Equals(ComponentSelector, ESearchCase::CaseSensitive))
				{
					Selected.Add(C);
				}
			}
			if (Selected.Num() != 1)
			{
				Failure = Fail(Lua, Session, Verb, FString::Printf(TEXT("%s has %d matching UAFComponents; expected exactly one (bind one with uaf_layerstack_bind_component)"), *Out.Actor->GetName(), Selected.Num()), Selected.IsEmpty() ? TEXT("component_not_found") : TEXT("component_ambiguous"));
				return false;
			}
			Out.Component = Selected[0];
		}
		else if (!ComponentSelector.IsEmpty())
		{
			TArray<USkeletalMeshComponent*> Meshes;
			Out.Actor->GetComponents<USkeletalMeshComponent>(Meshes);
			Out.SkeletalMesh = nullptr;
			for (USkeletalMeshComponent* C : Meshes)
			{
				if (C->GetName().Equals(ComponentSelector, ESearchCase::CaseSensitive)) { Out.SkeletalMesh = C; break; }
			}
			if (!Out.SkeletalMesh)
			{
				Failure = Fail(Lua, Session, Verb, FString::Printf(TEXT("no SkeletalMeshComponent named '%s' on %s"), *ComponentSelector, *Out.Actor->GetName()), TEXT("component_not_found"));
				return false;
			}
		}
		return true;
	}

	void FillTargetResult(sol::table& Result, const FRuntimeTarget& Target)
	{
		Result["actor"] = Str(Target.Actor->GetName());
		Result["actor_label"] = Str(Target.Actor->GetActorLabel(false));
		Result["world"] = Target.bEditorWorld ? "editor" : "pie";
		if (!Target.bEditorWorld) { Result["pie_instance"] = Target.PIEInstance; }
		if (Target.Component) { Result["component"] = Str(Target.Component->GetName()); }
	}

	enum class ELayerEvent { Enable, Disable, SetWeight };

	// UUAFLayeringUtils declares its statics without an access specifier (UAFLayeringUtils.h:15-41),
	// which makes them private C++ members; UHT still exposes them as UFUNCTIONs on the class, so
	// call them through reflection on the CDO. Parameter names follow the C++ declaration:
	// UAFComponent, LayerName | LayerIndex, LayerStackPath, [Weight] (UAFLayeringUtils.h:21-41).
	// Resolves UUAFLayeringUtils::EnableLayer, UUAFLayeringUtils::EnableLayerByIndex,
	// UUAFLayeringUtils::DisableLayer, UUAFLayeringUtils::DisableLayerByIndex,
	// UUAFLayeringUtils::SetLayerWeight and UUAFLayeringUtils::SetLayerWeightByIndex by
	// name through reflection (UAFLayeringUtils.h:14-41; the C++ entry points are private in 5.8).
	bool InvokeLayeringUtil(const TCHAR* FunctionName, UUAFComponent* Component, bool bByIndex, FName LayerName, int32 LayerIndex, const TSoftObjectPtr<UUAFLayerStack>& StackPtr, const float* WeightOrNull, FString& OutError)
	{
		UClass* UtilsClass = UUAFLayeringUtils::StaticClass();
		UFunction* Function = UtilsClass ? UtilsClass->FindFunctionByName(FunctionName) : nullptr;
		if (!Function)
		{
			OutError = FString::Printf(TEXT("UUAFLayeringUtils::%s not found by reflection"), FunctionName);
			return false;
		}
		FStructOnScope Params(Function);
		uint8* Mem = Params.GetStructMemory();
		const FObjectProperty* ComponentProp = FindFProperty<FObjectProperty>(Function, TEXT("UAFComponent"));
		const FSoftObjectProperty* StackProp = FindFProperty<FSoftObjectProperty>(Function, TEXT("LayerStackPath"));
		const FNameProperty* NameProp = bByIndex ? nullptr : FindFProperty<FNameProperty>(Function, TEXT("LayerName"));
		const FIntProperty* IndexProp = bByIndex ? FindFProperty<FIntProperty>(Function, TEXT("LayerIndex")) : nullptr;
		const FFloatProperty* WeightProp = WeightOrNull ? FindFProperty<FFloatProperty>(Function, TEXT("Weight")) : nullptr;
		if (!ComponentProp || !StackProp || (bByIndex ? !IndexProp : !NameProp) || (WeightOrNull && !WeightProp))
		{
			OutError = FString::Printf(TEXT("UUAFLayeringUtils::%s parameter layout changed (expected UAFComponent, %s, LayerStackPath%s)"), FunctionName, bByIndex ? TEXT("LayerIndex") : TEXT("LayerName"), WeightOrNull ? TEXT(", Weight") : TEXT(""));
			return false;
		}
		ComponentProp->SetObjectPropertyValue_InContainer(Mem, Component);
		StackProp->SetPropertyValue_InContainer(Mem, FSoftObjectPtr(StackPtr.ToSoftObjectPath()));
		if (bByIndex) { IndexProp->SetPropertyValue_InContainer(Mem, LayerIndex); }
		else { NameProp->SetPropertyValue_InContainer(Mem, LayerName); }
		if (WeightOrNull) { WeightProp->SetPropertyValue_InContainer(Mem, *WeightOrNull); }
		UObject* CDO = UtilsClass->GetDefaultObject();
		if (!CDO)
		{
			OutError = TEXT("UUAFLayeringUtils has no class default object");
			return false;
		}
		CDO->ProcessEvent(Function, Mem);
		return true;
	}

	sol::table DoLayerEvent(sol::state_view Lua, FLuaSessionData& Session, ELayerEvent Kind, sol::object TargetObj, sol::object LayerSelector, sol::object WeightObj, sol::optional<sol::table> OptsIn)
	{
		const TCHAR* Verb = Kind == ELayerEvent::Enable ? TEXT("uaf_layerstack_enable") : Kind == ELayerEvent::Disable ? TEXT("uaf_layerstack_disable") : TEXT("uaf_layerstack_set_weight");
		float Weight = 0.0f;
		FString Error, Status;
		if (Kind == ELayerEvent::SetWeight && !ParseWeight(WeightObj, Weight, Error))
		{
			return Fail(Lua, Session, Verb, Error, TEXT("invalid_request"));
		}
		FRuntimeTarget Target; sol::table Failure;
		if (!ResolveRuntimeTarget(Lua, TargetObj, /*bNeedUAFComponent*/true, Target, Failure, Session, Verb)) { return Failure; }

		// Resolve the layer stack: explicit opts.layer_stack, else the component's own asset.
		FString StackPath;
		if (OptsIn.has_value())
		{
			StackPath = NeoLuaStr::ToFString(OptsIn.value().get_or("layer_stack", std::string()));
		}
		UObject* ComponentAsset = ReadComponentStackAsset(Target.Component);
		if (StackPath.IsEmpty())
		{
			if (!ComponentAsset || !IsLayerStackClass(ComponentAsset->GetClass()))
			{
				return Fail(Lua, Session, Verb, FString::Printf(TEXT("%s.%s does not run a UAFLayerStack (asset: %s); pass opts.layer_stack for nested stacks"), *Target.Actor->GetName(), *Target.Component->GetName(), ComponentAsset ? *ComponentAsset->GetPathName() : TEXT("none")), TEXT("no_layer_stack"));
			}
			StackPath = ComponentAsset->GetPathName();
		}
		FStackView Stack;
		if (!ResolveStack(StackPath, Stack, Error)) { return Fail(Lua, Session, Verb, Error, TEXT("not_found")); }
		FLayerRef Ref;
		if (!ResolveLayerSelector(Stack, LayerSelector, /*bAllowBase*/false, Ref, Error, Status)) { return Fail(Lua, Session, Verb, Error, *Status); }
		if (!Target.Component->GetSystemReference().IsValid())
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("%s.%s has no allocated UAF system (component unregistered or asset invalid)"), *Target.Actor->GetName(), *Target.Component->GetName()), TEXT("no_system"));
		}
		// Editor world: the system is allocated for every InitMethod (AllocateSystem, AnimNextComponent.cpp:50-58)
		// but is disabled after its first update unless InitMethod == InitializeAndRun
		// (ModuleTickFunction.cpp:89-101 for InitializeAndPause / InitializeAndPauseInEditor in EWorldType::Editor,
		// AnimNextModuleInstance.cpp:271-274 for None). A queued event would never be processed, so refuse it.
		if (Target.bEditorWorld)
		{
			const FEnumProperty* InitMethodProp = FindFProperty<FEnumProperty>(UUAFComponent::StaticClass(), TEXT("InitMethod"));
			const FString InitMethodName = InitMethodProp ? ReadEnumName(InitMethodProp, Target.Component) : FString(TEXT("Unknown"));
			if (InitMethodName != TEXT("InitializeAndRun"))
			{
				sol::table PausedFailure = Fail(Lua, Session, Verb, FString::Printf(TEXT("%s.%s runs in the editor world with InitMethod %s: the system is allocated but paused after its first update, so layer events are never processed. Rebind with init_method='InitializeAndRun' or drive the layer in PIE."), *Target.Actor->GetName(), *Target.Component->GetName(), *InitMethodName), TEXT("system_paused"));
				PausedFailure["init_method"] = Str(InitMethodName);
				return PausedFailure;
			}
		}
		const FString LayerState = ReadEnumName(Stack.LayerProps.State, Ref.Layer);
		if (LayerState == TEXT("Disabled"))
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("layer '%s' is saved with state Disabled and is not part of the compiled graph; configure state='Enabled' and recompile first"), *Ref.Name.ToString()), TEXT("layer_not_compiled"));
		}

		// The trait compares FSoftObjectPath equality with the path baked at compile time
		// (FSoftObjectPath::ConstructFromObject(LayerStack)); build the same path here.
		const TSoftObjectPtr<UUAFLayerStack> StackPtr(FSoftObjectPath::ConstructFromObject(Stack.Asset));
		if (StackPtr.IsNull())
		{
			return Fail(Lua, Session, Verb, TEXT("layer stack soft path is null"), TEXT("error"));
		}
		const TCHAR* Method = TEXT("");
		switch (Kind)
		{
		case ELayerEvent::Enable: Method = Ref.bByIndex ? TEXT("EnableLayerByIndex") : TEXT("EnableLayer"); break;
		case ELayerEvent::Disable: Method = Ref.bByIndex ? TEXT("DisableLayerByIndex") : TEXT("DisableLayer"); break;
		case ELayerEvent::SetWeight: Method = Ref.bByIndex ? TEXT("SetLayerWeightByIndex") : TEXT("SetLayerWeight"); break;
		}
		if (!InvokeLayeringUtil(Method, Target.Component, Ref.bByIndex, Ref.Name, Ref.Index, StackPtr, Kind == ELayerEvent::SetWeight ? &Weight : nullptr, Error))
		{
			return Fail(Lua, Session, Verb, Error, TEXT("error"));
		}

		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		FillTargetResult(Result, Target);
		Result["layer_stack"] = Str(Stack.Path());
		sol::table LayerT = Lua.create_table();
		LayerT["name"] = Str(Ref.Name.ToString());
		LayerT["index"] = Ref.Index;
		Result["layer"] = LayerT;
		Result["method"] = Str(Method);
		Result["queued"] = true;
		if (Kind == ELayerEvent::SetWeight) { Result["weight"] = Weight; }
		Result["note"] = "events apply in the next graph update and blend over the layer's blend in/out time (0.5 s default); wait before reading the pose";
		Session.Log(FString::Printf(TEXT("[OK] %s(%s.%s, layer=%s#%d) -> %s queued"), Verb, *Target.Actor->GetName(), *Target.Component->GetName(), *Ref.Name.ToString(), Ref.Index, Method));
		return Result;
	}

	sol::table DoReadPose(sol::state_view Lua, FLuaSessionData& Session, sol::object TargetObj, sol::optional<sol::table> OptsIn)
	{
		const TCHAR* Verb = TEXT("uaf_layerstack_read_pose");
		FRuntimeTarget Target; sol::table Failure;
		if (!ResolveRuntimeTarget(Lua, TargetObj, /*bNeedUAFComponent*/false, Target, Failure, Session, Verb)) { return Failure; }
		if (!Target.SkeletalMesh)
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("%s has no SkeletalMeshComponent"), *Target.Actor->GetName()), TEXT("no_skeletal_mesh"));
		}
		USkeletalMesh* Mesh = Target.SkeletalMesh->GetSkeletalMeshAsset();
		if (!Mesh)
		{
			return Fail(Lua, Session, Verb, FString::Printf(TEXT("%s.%s has no skeletal mesh asset"), *Target.Actor->GetName(), *Target.SkeletalMesh->GetName()), TEXT("no_skeletal_mesh"));
		}

		bool bComponentSpace = true;
		int32 MaxBones = 16;
		TArray<FName> RequestedBones;
		if (OptsIn.has_value())
		{
			sol::table Opts = OptsIn.value();
			const FString Space = NeoLuaStr::ToFString(Opts.get_or("space", std::string("component"))).ToLower();
			if (Space != TEXT("component") && Space != TEXT("local"))
			{
				return Fail(Lua, Session, Verb, TEXT("space must be 'component' or 'local'"), TEXT("invalid_request"));
			}
			bComponentSpace = (Space == TEXT("component"));
			if (const sol::object MaxObj = Opts["max_bones"]; MaxObj.valid() && MaxObj != sol::lua_nil)
			{
				if (!MaxObj.is<double>() || MaxObj.as<double>() < 1) { return Fail(Lua, Session, Verb, TEXT("max_bones must be a positive integer"), TEXT("invalid_request")); }
				MaxBones = FMath::Clamp(static_cast<int32>(MaxObj.as<double>()), 1, 512);
			}
			if (const sol::object BonesObj = Opts["bones"]; BonesObj.valid() && BonesObj != sol::lua_nil)
			{
				if (!BonesObj.is<sol::table>()) { return Fail(Lua, Session, Verb, TEXT("bones must be an array of bone names"), TEXT("invalid_request")); }
				for (const auto& Pair : BonesObj.as<sol::table>())
				{
					if (!Pair.second.is<std::string>()) { return Fail(Lua, Session, Verb, TEXT("bones entries must be strings"), TEXT("invalid_request")); }
					RequestedBones.Add(FName(*NeoLuaStr::ToFString(Pair.second.as<std::string>())));
				}
			}
		}

		const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
		const TArray<FTransform>& RefLocal = RefSkeleton.GetRefBonePose();
		TArray<FTransform> Reference;
		TArray<FTransform> Current;
		if (bComponentSpace)
		{
			FAnimationRuntime::FillUpComponentSpaceTransforms(RefSkeleton, RefLocal, Reference);
			Current = Target.SkeletalMesh->GetComponentSpaceTransforms();
		}
		else
		{
			Reference = RefLocal;
			Current = Target.SkeletalMesh->GetBoneSpaceTransforms();
		}
		const int32 NumBones = FMath::Min(Current.Num(), Reference.Num());
		if (NumBones == 0)
		{
			return Fail(Lua, Session, Verb, TEXT("skeletal mesh component has no evaluated bone transforms yet (wait a frame after PIE start)"), TEXT("no_pose"));
		}

		double MaxTranslation = 0.0, MaxRotation = 0.0;
		TArray<double> DeltaT; DeltaT.SetNumZeroed(NumBones);
		TArray<double> DeltaR; DeltaR.SetNumZeroed(NumBones);
		for (int32 Index = 0; Index < NumBones; ++Index)
		{
			DeltaT[Index] = FVector::Dist(Current[Index].GetTranslation(), Reference[Index].GetTranslation());
			const FQuat Delta = Reference[Index].GetRotation().Inverse() * Current[Index].GetRotation();
			DeltaR[Index] = FMath::RadiansToDegrees(Delta.GetAngle());
			if (DeltaR[Index] > 180.0) { DeltaR[Index] = 360.0 - DeltaR[Index]; }
			MaxTranslation = FMath::Max(MaxTranslation, DeltaT[Index]);
			MaxRotation = FMath::Max(MaxRotation, DeltaR[Index]);
		}

		TArray<int32> BoneIndices;
		if (RequestedBones.Num() > 0)
		{
			for (const FName& Bone : RequestedBones)
			{
				const int32 Index = RefSkeleton.FindBoneIndex(Bone);
				if (Index == INDEX_NONE || Index >= NumBones)
				{
					return Fail(Lua, Session, Verb, FString::Printf(TEXT("bone '%s' not found on %s"), *Bone.ToString(), *Mesh->GetName()), TEXT("unknown_bone"));
				}
				BoneIndices.Add(Index);
			}
		}
		else
		{
			for (int32 Index = 0; Index < FMath::Min(NumBones, MaxBones); ++Index) { BoneIndices.Add(Index); }
		}

		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		FillTargetResult(Result, Target);
		Result["component"] = Str(Target.SkeletalMesh->GetName());
		Result["mesh"] = Str(Mesh->GetPathName());
		Result["space"] = bComponentSpace ? "component" : "local";
		Result["num_bones"] = NumBones;
		Result["max_ref_delta_translation"] = MaxTranslation;
		Result["max_ref_delta_rotation_deg"] = MaxRotation;
		sol::table Bones = Lua.create_table();
		int32 Out = 1;
		for (int32 Index : BoneIndices)
		{
			sol::table B = Lua.create_table();
			B["name"] = Str(RefSkeleton.GetBoneName(Index).ToString());
			B["index"] = Index;
			sol::table Tr = Lua.create_table();
			Tr["x"] = Current[Index].GetTranslation().X; Tr["y"] = Current[Index].GetTranslation().Y; Tr["z"] = Current[Index].GetTranslation().Z;
			B["translation"] = Tr;
			sol::table Ro = Lua.create_table();
			const FQuat Q = Current[Index].GetRotation();
			Ro["x"] = Q.X; Ro["y"] = Q.Y; Ro["z"] = Q.Z; Ro["w"] = Q.W;
			B["rotation"] = Ro;
			B["ref_delta_translation"] = DeltaT[Index];
			B["ref_delta_rotation_deg"] = DeltaR[Index];
			Bones[Out++] = B;
		}
		Result["bones"] = Bones;
		Session.Log(FString::Printf(TEXT("[OK] uaf_layerstack_read_pose(%s.%s) -> %d bones, max delta %.3f cm / %.3f deg"), *Target.Actor->GetName(), *Target.SkeletalMesh->GetName(), NumBones, MaxTranslation, MaxRotation));
		return Result;
	}

	// ---------------------------------------------------------------------------------------
	// Docs
	// ---------------------------------------------------------------------------------------
	const TArray<FLuaFunctionDoc> UAFLayeringDocs = {
		{ TEXT("uaf_layerstack_support()"),
		  TEXT("Capability probe for UAF Layer Stacks (UE 5.8, UAFLayering plugin). Returns {ok, available, plugin_enabled, engine_version, reason, layer_content_classes}. When this global is absent the module is a stub (UE < 5.8 or plugin missing)."),
		  TEXT("table") },
		{ TEXT("create_asset(path, 'UAFLayerStack')"),
		  TEXT("Core verb (alias 'uaflayerstack'): creates a UUAFLayerStack through UUAFLayerStackFactory with editor data, an empty base layer and a first compile. open_asset(path) returns the enriched handle (info/list/add/configure/remove/compile/bind_component)."),
		  TEXT("asset handle or nil") },
		{ TEXT("uaf_layerstack_info(path)"),
		  TEXT("Reflection read of a layer stack: {ok, path, compilation_state, num_layers, layers={ {index, name, is_base, state, asset, asset_class, enabled, weight, blend_mode, blend_option, blend_in_time, blend_out_time, blend_curve, blend_mask, blend_profile} }}. Index follows the engine: base layer = 0, first real layer = 1 (the same numbers the ByIndex runtime verbs use)."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_add_layer(path, {name=, asset=, weight?=1, enabled?=true, blend_mode?='Blend'|'Additive'|'CacheOnly', blend_option?='Linear', blend_in_time?=0.5, blend_out_time?=0.5, state?='Enabled'|'PreviewDisabled'|'Disabled', set_name?, blend_mask?, blend_curve?, blend_profile?})"),
		  TEXT("Append a layer on top of the stack. asset must be a UAF graph-factory asset (AnimSequence, BlendSpace, UAFAnimGraph). Names must be unique and non-empty; weight is 0..1; unknown keys refuse the whole call before any write. Undoable; recompiles the stack. Returns {ok, index, name, compilation_state, layer}."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_configure_layer(path, layer, opts)"),
		  TEXT("Change authoring-time defaults of an existing layer (layer = name or index). Same keys as add_layer. The base layer (index 0) accepts only name and asset. state='Disabled' removes the layer from the compiled graph (runtime enable cannot revive it); use enabled=false for a runtime-toggleable default. Returns {ok, changed, compilation_state, layer}."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_remove_layer(path, layer)"),
		  TEXT("Remove a non-base layer (name or index >= 1) under a transaction and recompile. Refuses the base layer like the engine. Returns {ok, removed, removed_index, num_layers, compilation_state}."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_compile(path)"),
		  TEXT("Synchronous UE::UAF::UncookedOnly::Compilation::RequestAssetCompilation and CompilationState readback. Returns {ok, compilation_state}; ok is false for CompiledWithErrors/Invalid."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_bind_component(actor, {layer_stack=, component?=, mesh?=, init_method?=, output_component?=})"),
		  TEXT("Editor-world setup: find or add a UAFComponent on the actor (name or label), require/create a SkeletalMeshComponent (mesh= creates one from a skeletal mesh path), assign the layer stack as the system asset while unregistered, optionally set InitMethod (default InitializeAndPauseInEditor: editor-world systems stay paused, PIE runs; InitializeAndRun ticks in the editor too). Undoable. Returns {ok, actor, component, skeletal_mesh_component, layer_stack, init_method, system_valid}."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_enable(target, layer, opts?)"),
		  TEXT("Queue an EnableLayer event through UUAFLayeringUtils::EnableLayer / EnableLayerByIndex on a running UAF system. target = actor label string or {actor=|label=, component?=, pie_instance?=, world?='pie'|'editor'} (PIE by default). layer = name or index (base = 0 is refused). opts.layer_stack overrides the stack resolved from the component asset. The layer name/index is validated against the asset because the engine silently ignores mismatches. world='editor' additionally requires the component to be bound with init_method='InitializeAndRun' (other init methods leave the editor-world system allocated but paused). Failure statuses: no_pie, actor_not_found, component_not_found, no_system, system_paused, unknown_layer, base_layer, layer_not_compiled."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_disable(target, layer, opts?)"),
		  TEXT("Queue a DisableLayer event (UUAFLayeringUtils::DisableLayer / DisableLayerByIndex). Same target/layer rules as uaf_layerstack_enable. The layer blends out over its blend-out time."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_set_weight(target, layer, weight, opts?)"),
		  TEXT("Queue a SetLayerWeight event (UUAFLayeringUtils::SetLayerWeight / SetLayerWeightByIndex). weight must be finite and within [0, 1] (engine authoring clamp; the runtime does not clamp). While a layer is disabled only its target weight changes."),
		  TEXT("table") },
		{ TEXT("uaf_layerstack_read_pose(target, {bones?={'thigh_l',...}, space?='component'|'local', max_bones?=16})"),
		  TEXT("Read the output SkeletalMeshComponent bone transforms and their deviation from the reference pose: {ok, num_bones, max_ref_delta_translation, max_ref_delta_rotation_deg, bones={ {name, index, translation, rotation, ref_delta_translation, ref_delta_rotation_deg} }}. Use it to verify weight 0 (reference pose) vs weight 1 (animated) after playtest_wait; there is no public getter for the trait's effective weight."),
		  TEXT("table") },
	};

	void BindHandle(sol::state_view Lua, FLuaSessionData& Session, sol::table AssetObj)
	{
		const std::string Path = AssetObj.get<std::string>("path");
		AssetObj["_help_text"] =
			"UAFLayerStack enrichment (UE 5.8, UAFLayering plugin).\n"
			"  info()                      -> uaf_layerstack_info(path)\n"
			"  list('layers')              -> layers array from info() (base layer = index 0)\n"
			"  add('layer', opts)          -> uaf_layerstack_add_layer(path, opts)\n"
			"  configure(layer, opts)      -> uaf_layerstack_configure_layer(path, layer, opts)\n"
			"  remove(layer)               -> uaf_layerstack_remove_layer(path, layer)\n"
			"  compile()                   -> uaf_layerstack_compile(path)\n"
			"  bind_component(actor, opts) -> uaf_layerstack_bind_component(actor, {layer_stack=path, ...})\n"
			"Runtime events use the globals uaf_layerstack_enable/disable/set_weight and uaf_layerstack_read_pose.\n";
		AssetObj.set_function("info", [&Session, Path](sol::table, sol::this_state S) { return DoInfo(sol::state_view(S), Session, Path); });
		AssetObj.set_function("help", [](sol::table Self) { return Self.get<std::string>("_help_text"); });
		AssetObj.set_function("list", [&Session, Path](sol::table, sol::optional<std::string> Kind, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString K = NeoLuaStr::ToFStringOpt(Kind, TEXT("layers")).ToLower();
			if (K != TEXT("layers"))
			{
				return Fail(LuaView, Session, TEXT("list"), FString::Printf(TEXT("unknown list kind '%s' (known: layers)"), *K), TEXT("invalid_request"));
			}
			sol::table Info = DoInfo(LuaView, Session, Path);
			if (!Info.get_or("ok", false)) { return Info; }
			return Info.get<sol::object>("layers");
		});
		AssetObj.set_function("add", [&Session, Path](sol::table, const std::string& Kind, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			if (NeoLuaStr::ToFString(Kind).ToLower() != TEXT("layer"))
			{
				return Fail(LuaView, Session, TEXT("add"), FString::Printf(TEXT("unknown add kind '%s' (known: layer)"), UTF8_TO_TCHAR(Kind.c_str())), TEXT("invalid_request"));
			}
			return DoAddLayer(LuaView, Session, Path, Opts);
		});
		AssetObj.set_function("configure", [&Session, Path](sol::table, sol::object Layer, sol::optional<sol::table> Opts, sol::this_state S) { return DoConfigureLayer(sol::state_view(S), Session, Path, Layer, Opts); });
		AssetObj.set_function("remove", [&Session, Path](sol::table, sol::object Layer, sol::this_state S) { return DoRemoveLayer(sol::state_view(S), Session, Path, Layer); });
		AssetObj.set_function("compile", [&Session, Path](sol::table, sol::this_state S) { return DoCompile(sol::state_view(S), Session, Path); });
		AssetObj.set_function("bind_component", [&Session, Path](sol::table, const std::string& Actor, sol::optional<sol::table> Opts, sol::this_state S)
		{
			sol::state_view LuaView(S);
			sol::table Merged = LuaView.create_table();
			if (Opts.has_value()) { for (const auto& Pair : Opts.value()) { Merged[Pair.first] = Pair.second; } }
			Merged["layer_stack"] = Path;
			return DoBindComponent(LuaView, Session, Actor, sol::optional<sol::table>(Merged));
		});
	}
} // anonymous namespace

	const TArray<FLuaFunctionDoc>& GetUAFLayeringLuaDocs()
	{
		return UAFLayeringDocs;
	}

	bool IsLayerStackClassAvailable()
	{
		return ResolveClassByPath(LayerStackClassPath) != nullptr;
	}

	UObject* CreateLayerStackAsset(const FString& PackagePath, const FString& AssetName, FString& OutError)
	{
		UClass* LayerStackClass = ResolveClassByPath(LayerStackClassPath);
		if (!LayerStackClass)
		{
			OutError = TEXT("UAFLayerStack class unavailable (UAFLayering plugin not loaded)");
			return nullptr;
		}
		// Exact SupportedClass match on the CDOs, like NeoBlueprint::FindFactoryForClass
		// (BlueprintUtils.cpp:3035-3080); bCreateNew is protected so go through the public
		// CanCreateNew() (Factory.h:55-58). Then a fresh factory instance: IAssetTools::CreateAsset
		// (IAssetTools.h:349) runs ConfigureProperties/FactoryCreateNew on the object it is given,
		// which must never be the class default object.
		UClass* FactoryClass = nullptr;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(UFactory::StaticClass()) || It->HasAnyClassFlags(CLASS_Abstract)) { continue; }
			const UFactory* CDO = It->GetDefaultObject<UFactory>();
			if (CDO && CDO->CanCreateNew() && CDO->SupportedClass == LayerStackClass)
			{
				FactoryClass = *It;
				break;
			}
		}
		if (!FactoryClass)
		{
			OutError = TEXT("no UFactory with SupportedClass UAFLayerStack (UAFLayeringEditor module not loaded)");
			return nullptr;
		}
		UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
		if (!Factory)
		{
			OutError = FString::Printf(TEXT("could not instantiate factory %s"), *FactoryClass->GetName());
			return nullptr;
		}
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		UObject* Asset = AssetTools.CreateAsset(AssetName, PackagePath, LayerStackClass, Factory);
		if (!Asset)
		{
			OutError = FString::Printf(TEXT("IAssetTools::CreateAsset failed for %s/%s"), *PackagePath, *AssetName);
		}
		return Asset;
	}

	void BindUAFLayeringLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("uaf_layerstack_support", [](sol::this_state S) { return DoSupport(sol::state_view(S)); });
		Lua.set_function("uaf_layerstack_info", [&Session](const std::string& Path, sol::this_state S) { return DoInfo(sol::state_view(S), Session, Path); });
		Lua.set_function("uaf_layerstack_compile", [&Session](const std::string& Path, sol::this_state S) { return DoCompile(sol::state_view(S), Session, Path); });
		Lua.set_function("uaf_layerstack_add_layer", [&Session](const std::string& Path, sol::optional<sol::table> Opts, sol::this_state S) { return DoAddLayer(sol::state_view(S), Session, Path, Opts); });
		Lua.set_function("uaf_layerstack_configure_layer", [&Session](const std::string& Path, sol::object Layer, sol::optional<sol::table> Opts, sol::this_state S) { return DoConfigureLayer(sol::state_view(S), Session, Path, Layer, Opts); });
		Lua.set_function("uaf_layerstack_remove_layer", [&Session](const std::string& Path, sol::object Layer, sol::this_state S) { return DoRemoveLayer(sol::state_view(S), Session, Path, Layer); });
		Lua.set_function("uaf_layerstack_bind_component", [&Session](const std::string& Actor, sol::optional<sol::table> Opts, sol::this_state S) { return DoBindComponent(sol::state_view(S), Session, Actor, Opts); });
		Lua.set_function("uaf_layerstack_enable", [&Session](sol::object Target, sol::object Layer, sol::optional<sol::table> Opts, sol::this_state S) { return DoLayerEvent(sol::state_view(S), Session, ELayerEvent::Enable, Target, Layer, sol::object(), Opts); });
		Lua.set_function("uaf_layerstack_disable", [&Session](sol::object Target, sol::object Layer, sol::optional<sol::table> Opts, sol::this_state S) { return DoLayerEvent(sol::state_view(S), Session, ELayerEvent::Disable, Target, Layer, sol::object(), Opts); });
		Lua.set_function("uaf_layerstack_set_weight", [&Session](sol::object Target, sol::object Layer, sol::object Weight, sol::optional<sol::table> Opts, sol::this_state S) { return DoLayerEvent(sol::state_view(S), Session, ELayerEvent::SetWeight, Target, Layer, Weight, Opts); });
		Lua.set_function("uaf_layerstack_read_pose", [&Session](sol::object Target, sol::optional<sol::table> Opts, sol::this_state S) { return DoReadPose(sol::state_view(S), Session, Target, Opts); });
		Lua.set_function("_enrich_uaf_layerstack", [&Session](sol::table AssetObj, sol::this_state S) { BindHandle(sol::state_view(S), Session, AssetObj); });
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_NSAI_UAFLAYERING_INTEGRATION
