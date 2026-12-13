#ifndef WITH_NSAI_PCG_INTEGRATION
#define WITH_NSAI_PCG_INTEGRATION 0
#endif
#if WITH_NSAI_PCG_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"
#include "ScopedTransaction.h"

#include "PCGGraph.h"
#include "PCGSubgraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "PCGComponent.h"
#include "PCGEdge.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Engine/StaticMesh.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"
#include "PCGManagedResource.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
#include "Nodes/PCGEditorGraphNodeBase.h"
#include "Elements/PCGUserParameterGet.h"
#endif

#include "UObject/UnrealType.h"
#include "UObject/PropertyAccessUtil.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "PCGExtensionBinding.h"
#include "PCGInteropsBinding.h"
#include "PCGStandaloneGeneration.h"
#include "NSAIPCGLuaBinding.h"
#include "NSAIPCGStandaloneLua.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// HELPERS
// ============================================================================

namespace
{

const char* PropertyBagTypeToString(EPropertyBagPropertyType Type)
{
	switch (Type)
	{
	case EPropertyBagPropertyType::Bool:       return "Bool";
	case EPropertyBagPropertyType::Byte:       return "Byte";
	case EPropertyBagPropertyType::Int32:      return "Int32";
	case EPropertyBagPropertyType::Int64:      return "Int64";
	case EPropertyBagPropertyType::Float:      return "Float";
	case EPropertyBagPropertyType::Double:     return "Double";
	case EPropertyBagPropertyType::Name:       return "Name";
	case EPropertyBagPropertyType::String:     return "String";
	case EPropertyBagPropertyType::Text:       return "Text";
	case EPropertyBagPropertyType::Enum:       return "Enum";
	case EPropertyBagPropertyType::Struct:     return "Struct";
	case EPropertyBagPropertyType::Object:     return "Object";
	case EPropertyBagPropertyType::SoftObject: return "SoftObject";
	case EPropertyBagPropertyType::Class:      return "Class";
	case EPropertyBagPropertyType::SoftClass:  return "SoftClass";
	case EPropertyBagPropertyType::UInt32:     return "UInt32";
	case EPropertyBagPropertyType::UInt64:     return "UInt64";
	default: return "Unknown";
	}
}

// Read a parameter value from the property bag as a string for display
FString GetParameterValueAsString(const FInstancedPropertyBag& Bag, const FPropertyBagPropertyDesc& Desc)
{
	switch (Desc.ValueType)
	{
	case EPropertyBagPropertyType::Bool:
	{
		auto Val = Bag.GetValueBool(Desc.Name);
		return Val.IsValid() ? (Val.GetValue() ? TEXT("true") : TEXT("false")) : TEXT("?");
	}
	case EPropertyBagPropertyType::Int32:
	{
		auto Val = Bag.GetValueInt32(Desc.Name);
		return Val.IsValid() ? FString::FromInt(Val.GetValue()) : TEXT("?");
	}
	case EPropertyBagPropertyType::Float:
	{
		auto Val = Bag.GetValueFloat(Desc.Name);
		return Val.IsValid() ? FString::SanitizeFloat(Val.GetValue()) : TEXT("?");
	}
	case EPropertyBagPropertyType::Double:
	{
		auto Val = Bag.GetValueDouble(Desc.Name);
		return Val.IsValid() ? FString::SanitizeFloat(Val.GetValue()) : TEXT("?");
	}
	case EPropertyBagPropertyType::Name:
	{
		auto Val = Bag.GetValueName(Desc.Name);
		return Val.IsValid() ? Val.GetValue().ToString() : TEXT("?");
	}
	case EPropertyBagPropertyType::String:
	{
		auto Val = Bag.GetValueString(Desc.Name);
		return Val.IsValid() ? Val.GetValue() : TEXT("?");
	}
	default:
	{
		// For complex types, use ExportText via the property bag's underlying struct
		const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
		if (!BagStruct) return TEXT("?");
		const FProperty* Prop = BagStruct->FindPropertyByName(Desc.Name);
		if (!Prop) return TEXT("?");
		const uint8* Memory = Bag.GetValue().GetMemory();
		if (!Memory) return TEXT("?");
		const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Memory);
		if (!ValuePtr) return TEXT("?");
		FString ValueStr;
		Prop->ExportTextItem_Direct(ValueStr, ValuePtr, nullptr, nullptr, PPF_None);
		if (ValueStr.Len() > 120) ValueStr = ValueStr.Left(117) + TEXT("...");
		return ValueStr;
	}
	}
}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
int32 GetPCGGridExponentialCompat(const UPCGGraph* PCGGraph)
{
	if (!PCGGraph)
	{
		return 0;
	}

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
	const double Multiplier = PCGGraph->GetGridSizeMultiplier();
	return FMath::RoundToInt(FMath::Log2(FMath::Max(Multiplier, static_cast<double>(UE_KINDA_SMALL_NUMBER))));
#else
	return static_cast<int32>(PCGGraph->GetGridExponential());
#endif
}
#endif

FString PCGPropertyBagResultToString(EPropertyBagResult Result)
{
	switch (Result)
	{
	case EPropertyBagResult::Success: return TEXT("success");
	case EPropertyBagResult::TypeMismatch: return TEXT("type mismatch");
	case EPropertyBagResult::OutOfBounds: return TEXT("out of bounds");
	case EPropertyBagResult::PropertyNotFound: return TEXT("property not found");
	default: return FString::Printf(TEXT("property bag error %d"), static_cast<int32>(Result));
	}
}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
FString PCGPropertyBagAlterationResultToString(EPropertyBagAlterationResult Result)
{
	switch (Result)
	{
	case EPropertyBagAlterationResult::Success: return TEXT("success");
	case EPropertyBagAlterationResult::InternalError: return TEXT("internal error");
	case EPropertyBagAlterationResult::PropertyNameEmpty: return TEXT("property name is empty");
	case EPropertyBagAlterationResult::PropertyNameInvalidCharacters: return TEXT("property name has invalid characters");
	case EPropertyBagAlterationResult::SourcePropertyNotFound: return TEXT("source property not found");
	case EPropertyBagAlterationResult::TargetPropertyNotFound: return TEXT("target property not found");
	case EPropertyBagAlterationResult::TargetPropertyAlreadyExists: return TEXT("property already exists");
	default: return FString::Printf(TEXT("property bag alteration error %d"), static_cast<int32>(Result));
	}
}
#endif

bool PCGApplyValueThroughPublicAPI(UPCGGraphInterface* GraphInterface, const FPropertyBagPropertyDesc& Desc, sol::object ValueObj, FString& OutError)
{
	if (!GraphInterface)
	{
		OutError = TEXT("missing graph interface");
		return false;
	}

	FInstancedPropertyBag Scratch;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	EPropertyBagAlterationResult AddResult = Scratch.AddProperties({ Desc }, /*bOverwrite=*/ false);
	if (AddResult != EPropertyBagAlterationResult::Success)
	{
		OutError = TEXT("could not create temporary property bag entry");
		return false;
	}
#else
	Scratch.AddProperties({ Desc });
#endif

	if (!NeoLuaProperty::SetPropertyBagValue(Scratch, Desc.Name, ValueObj, OutError))
	{
		return false;
	}

	auto Finish = [&OutError](EPropertyBagResult Result) -> bool
	{
		if (Result == EPropertyBagResult::Success)
		{
			return true;
		}
		OutError = FString::Printf(TEXT("SetGraphParameter failed: %s"), *PCGPropertyBagResultToString(Result));
		return false;
	};

	if (Desc.ContainerTypes.Num() > 0)
	{
		if (UPCGGraph* Graph = Cast<UPCGGraph>(GraphInterface))
		{
			bool bWrote = false;
			Graph->UpdateUserParametersStruct([&](FInstancedPropertyBag& UserParameters)
			{
				bWrote = NeoLuaProperty::SetPropertyBagValue(UserParameters, Desc.Name, ValueObj, OutError);
			});
			return bWrote;
		}
		OutError = TEXT("container value writes require a UPCGGraph because UPCGGraphInterface only exposes array/set mutation callbacks");
		return false;
	}

	switch (Desc.ValueType)
	{
	case EPropertyBagPropertyType::Bool:
	{
		auto Value = Scratch.GetValueBool(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Byte:
	{
		auto Value = Scratch.GetValueByte(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Int32:
	{
		auto Value = Scratch.GetValueInt32(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Int64:
	{
		auto Value = Scratch.GetValueInt64(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Float:
	{
		auto Value = Scratch.GetValueFloat(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Double:
	{
		auto Value = Scratch.GetValueDouble(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Name:
	{
		auto Value = Scratch.GetValueName(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::String:
	{
		auto Value = Scratch.GetValueString(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Enum:
	{
		if (const UEnum* Enum = Cast<UEnum>(Desc.ValueTypeObject.Get()))
		{
			auto Value = Scratch.GetValueEnum(Desc.Name, Enum);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue(), Enum)) : false;
		}
		auto Value = Scratch.GetValueByte(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::SoftObject:
	{
		auto Value = Scratch.GetValueSoftPath(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::SoftClass:
	{
		auto Value = Scratch.GetValueSoftPath(Desc.Name);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION <= 5
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, TSoftClassPtr<UObject>(Value.GetValue()))) : false;
#else
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, FSoftClassPath(Value.GetValue().ToString()))) : false;
#endif
	}
	case EPropertyBagPropertyType::Object:
	{
		auto Value = Scratch.GetValueObject(Desc.Name, UObject::StaticClass());
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Class:
	{
		auto Value = Scratch.GetValueClass(Desc.Name);
		return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, Value.GetValue())) : false;
	}
	case EPropertyBagPropertyType::Struct:
	{
		const UScriptStruct* Struct = Cast<UScriptStruct>(Desc.ValueTypeObject.Get());
		if (Struct == TBaseStructure<FVector>::Get())
		{
			auto Value = Scratch.GetValueStruct<FVector>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		if (Struct == TBaseStructure<FRotator>::Get())
		{
			auto Value = Scratch.GetValueStruct<FRotator>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		if (Struct == TBaseStructure<FTransform>::Get())
		{
			auto Value = Scratch.GetValueStruct<FTransform>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		if (Struct == TBaseStructure<FVector4>::Get())
		{
			auto Value = Scratch.GetValueStruct<FVector4>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		if (Struct == TBaseStructure<FVector2D>::Get())
		{
			auto Value = Scratch.GetValueStruct<FVector2D>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		if (Struct == TBaseStructure<FQuat>::Get())
		{
			auto Value = Scratch.GetValueStruct<FQuat>(Desc.Name);
			return Value.IsValid() ? Finish(GraphInterface->SetGraphParameter(Desc.Name, *Value.GetValue())) : false;
		}
		break;
	}
	default:
		break;
	}

	if (UPCGGraph* Graph = Cast<UPCGGraph>(GraphInterface))
	{
		bool bWrote = false;
		Graph->UpdateUserParametersStruct([&](FInstancedPropertyBag& UserParameters)
		{
			bWrote = NeoLuaProperty::SetPropertyBagValue(UserParameters, Desc.Name, ValueObj, OutError);
		});
		return bWrote;
	}

	OutError = FString::Printf(TEXT("parameter type '%s' is not supported by UPCGGraphInterface::SetGraphParameter"), UTF8_TO_TCHAR(PropertyBagTypeToString(Desc.ValueType)));
	return false;
}

// Set a property by name on a UObject via reflection (same pattern as EQS)
bool SetPropertyByReflection(UObject* Obj, const FString& PropName, const FString& Value)
{
	if (!Obj) return false;

	FProperty* Prop = NeoLuaProperty::FindPropertyByName(Obj->GetClass(), PropName);
	if (!Prop) return false;

	void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Obj);
	if (!ValuePtr) return false;
	FString Error;
	if (!NeoLuaProperty::SetPropertyValueFromStringSafe(Prop, ValuePtr, Obj, Value, Error))
	{
		return false;
	}

#if WITH_EDITOR
	FPropertyChangedEvent ChangedEvent(Prop);
	Obj->PostEditChangeProperty(ChangedEvent);
#endif

	return true;
}

// Get editable properties on a UPCGSettings subclass (skipping base class props)
sol::table GetSettingsProperties(UPCGSettings* Settings, sol::state_view& Lua)
{
	sol::table Props = Lua.create_table();
	if (!Settings) return Props;

	int32 Idx = 1;
	for (TFieldIterator<FProperty> PropIt(Settings->GetClass()); PropIt; ++PropIt)
	{
		FProperty* Property = *PropIt;
		if (!Property->HasAnyPropertyFlags(CPF_Edit)) continue;
		if (Property->HasAnyPropertyFlags(CPF_Deprecated)) continue;
		if (Property->GetOwnerClass() == UPCGSettings::StaticClass()) continue;
		if (Property->IsA<FDelegateProperty>() || Property->IsA<FMulticastDelegateProperty>()) continue;

		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Settings);
		if (!ValuePtr) continue;

		sol::table PropEntry = Lua.create_table();
		PropEntry["name"] = TCHAR_TO_UTF8(*Property->GetName());

		// Enum
		if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
		{
			if (UEnum* Enum = EnumProp->GetEnum())
			{
				FNumericProperty* UnderlyingProp = EnumProp->GetUnderlyingProperty();
				int64 EnumValue = UnderlyingProp->GetSignedIntPropertyValue(
					EnumProp->ContainerPtrToValuePtr<void>(Settings));
				PropEntry["type"] = "Enum";
				PropEntry["value"] = TCHAR_TO_UTF8(*Enum->GetNameStringByValue(EnumValue));
				Props[Idx++] = PropEntry;
				continue;
			}
		}

		// TEnumAsByte
		if (FByteProperty* ByteProp = CastField<FByteProperty>(Property))
		{
			if (UEnum* Enum = ByteProp->GetIntPropertyEnum())
			{
				uint8 ByteValue = ByteProp->GetPropertyValue_InContainer(Settings);
				PropEntry["type"] = "Enum";
				PropEntry["value"] = TCHAR_TO_UTF8(*Enum->GetNameStringByValue(ByteValue));
				Props[Idx++] = PropEntry;
				continue;
			}
		}

		// Generic export
		FString ValueStr;
		Property->ExportTextItem_Direct(ValueStr, ValuePtr, nullptr, nullptr, PPF_None);
		if (ValueStr.Len() > 120) ValueStr = ValueStr.Left(117) + TEXT("...");

		PropEntry["type"] = TCHAR_TO_UTF8(*Property->GetCPPType());
		PropEntry["value"] = TCHAR_TO_UTF8(*ValueStr);
		Props[Idx++] = PropEntry;
	}
	return Props;
}

} // anonymous namespace

// ============================================================================
// BINDING
// ============================================================================

// ============================================================================
// Static Mesh Spawner mesh selector + generated resources
// ============================================================================

static sol::table DescribeSpawnerMeshes(const UPCGStaticMeshSpawnerSettings* Spawner, sol::state_view& Lua)
{
	sol::table T = Lua.create_table();
	T["selector_class"] = Spawner->MeshSelectorParameters ? TCHAR_TO_UTF8(*Spawner->MeshSelectorParameters->GetClass()->GetName()) : "";
	sol::table Entries = Lua.create_table();
	int32 Index = 1;
	if (const UPCGMeshSelectorWeighted* Weighted = Cast<UPCGMeshSelectorWeighted>(Spawner->MeshSelectorParameters))
	{
		for (const FPCGMeshSelectorWeightedEntry& Entry : Weighted->MeshEntries)
		{
			sol::table E = Lua.create_table();
			E["mesh"] = TCHAR_TO_UTF8(*Entry.Descriptor.StaticMesh.ToSoftObjectPath().ToString());
			E["weight"] = Entry.Weight;
			Entries[Index++] = E;
		}
	}
	T["entries"] = Entries;
	T["count"] = Index - 1;
	return T;
}

/**
 * configure("node", { mesh="/Game/..", weight=1 }) or { meshes={ "/Game/A", { mesh="/Game/B", weight=3 } }, append=false }
 * on a Static Mesh Spawner: installs the weighted selector and replaces (or appends to) its entries.
 * Returns false with OutError on misuse; true with OutSet unchanged when no mesh keys are present.
 */
static bool ApplySpawnerMeshes(UPCGSettings* Settings, const sol::table& Params, int32& OutSet, FString& OutError)
{
	sol::object MeshObj = Params["mesh"];
	sol::object MeshesObj = Params["meshes"];
	const bool bHasMesh = MeshObj.valid() && !MeshObj.is<sol::lua_nil_t>();
	const bool bHasMeshes = MeshesObj.valid() && !MeshesObj.is<sol::lua_nil_t>();
	if (!bHasMesh && !bHasMeshes)
	{
		return true;
	}
	UPCGStaticMeshSpawnerSettings* Spawner = Cast<UPCGStaticMeshSpawnerSettings>(Settings);
	if (!Spawner)
	{
		OutError = FString::Printf(TEXT("'mesh'/'meshes' only apply to Static Mesh Spawner nodes (this node is %s)"), Settings ? *Settings->GetClass()->GetName() : TEXT("empty"));
		return false;
	}
	struct FRequested { FString Path; int32 Weight = 1; };
	TArray<FRequested> Requested;
	if (bHasMesh)
	{
		if (!MeshObj.is<std::string>())
		{
			OutError = TEXT("'mesh' must be a static mesh asset path");
			return false;
		}
		Requested.Add({ NeoLuaStr::ToFString(MeshObj.as<std::string>()), Params.get_or("weight", 1) });
	}
	if (bHasMeshes)
	{
		if (!MeshesObj.is<sol::table>())
		{
			OutError = TEXT("'meshes' must be a list of asset paths or { mesh=, weight= } tables");
			return false;
		}
		sol::table List = MeshesObj.as<sol::table>();
		for (auto& kv : List)
		{
			if (kv.second.is<std::string>())
			{
				Requested.Add({ NeoLuaStr::ToFString(kv.second.as<std::string>()), 1 });
			}
			else if (kv.second.is<sol::table>())
			{
				sol::table E = kv.second.as<sol::table>();
				std::string P = E.get_or<std::string>("mesh", "");
				if (P.empty())
				{
					P = E.get_or<std::string>("path", "");
				}
				if (P.empty())
				{
					OutError = TEXT("'meshes' entries need mesh=<asset path>");
					return false;
				}
				Requested.Add({ NeoLuaStr::ToFString(P), E.get_or("weight", 1) });
			}
			else
			{
				OutError = TEXT("'meshes' entries must be strings or tables");
				return false;
			}
		}
	}
	if (Requested.Num() == 0)
	{
		OutError = TEXT("no meshes given");
		return false;
	}
	TArray<FPCGMeshSelectorWeightedEntry> NewEntries;
	for (const FRequested& R : Requested)
	{
		UStaticMesh* Mesh = NeoLuaAsset::Resolve<UStaticMesh>(R.Path);
		if (!Mesh)
		{
			OutError = FString::Printf(TEXT("static mesh not found: %s"), *R.Path);
			return false;
		}
		NewEntries.Add(FPCGMeshSelectorWeightedEntry(TSoftObjectPtr<UStaticMesh>(Mesh), FMath::Max(0, R.Weight)));
	}

	Spawner->Modify();
	if (!Spawner->MeshSelectorParameters || !Spawner->MeshSelectorParameters->IsA<UPCGMeshSelectorWeighted>())
	{
		Spawner->SetMeshSelectorType(UPCGMeshSelectorWeighted::StaticClass());
	}
	UPCGMeshSelectorWeighted* Weighted = Cast<UPCGMeshSelectorWeighted>(Spawner->MeshSelectorParameters);
	if (!Weighted)
	{
		OutError = TEXT("could not install the weighted mesh selector");
		return false;
	}
	Weighted->Modify();
	if (!Params.get_or("append", false))
	{
		Weighted->MeshEntries.Reset();
	}
	Weighted->MeshEntries.Append(NewEntries);
#if WITH_EDITOR
	Weighted->PostEditChange();
	Spawner->PostEditChange();
#endif
	OutSet += NewEntries.Num();
	return true;
}

/** Iterates a component's managed (generated) resources across engine versions. */
static void ForEachPCGManagedResourceCompat(UPCGComponent* Comp, TFunctionRef<void(UPCGManagedResource*)> Fn)
{
	if (!Comp)
	{
		return;
	}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
	if (Comp->AreManagedResourcesAccessible())
	{
		Comp->ForEachManagedResource(Fn);
	}
#else
	if (const FArrayProperty* Prop = FindFProperty<FArrayProperty>(UPCGComponent::StaticClass(), TEXT("GeneratedResources")))
	{
		FScriptArrayHelper Helper(Prop, Prop->ContainerPtrToValuePtr<void>(Comp));
		const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Prop->Inner);
		for (int32 i = 0; Inner && i < Helper.Num(); ++i)
		{
			if (UPCGManagedResource* Resource = Cast<UPCGManagedResource>(Inner->GetObjectPropertyValue(Helper.GetRawPtr(i))))
			{
				Fn(Resource);
			}
		}
	}
#endif
}

/** GeneratedComponent / GeneratedComponents are protected on the managed-component resources; read them by reflection. */
static void CollectPCGManagedComponents(UPCGManagedResource* Resource, TArray<UActorComponent*>& OutComponents)
{
	if (!Resource)
	{
		return;
	}
	for (TFieldIterator<FProperty> It(Resource->GetClass()); It; ++It)
	{
		const FName Name = It->GetFName();
		if (Name != TEXT("GeneratedComponent") && Name != TEXT("GeneratedComponents"))
		{
			continue;
		}
		if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(*It))
		{
			const FSoftObjectPtr& Ptr = Soft->GetPropertyValue_InContainer(Resource);
			if (UActorComponent* AC = Cast<UActorComponent>(Ptr.Get()))
			{
				OutComponents.Add(AC);
			}
		}
		else if (const FArrayProperty* Array = CastField<FArrayProperty>(*It))
		{
			const FSoftObjectProperty* Inner = CastField<FSoftObjectProperty>(Array->Inner);
			FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Resource));
			for (int32 i = 0; Inner && i < Helper.Num(); ++i)
			{
				const FSoftObjectPtr& Ptr = Inner->GetPropertyValue(Helper.GetRawPtr(i));
				if (UActorComponent* AC = Cast<UActorComponent>(Ptr.Get()))
				{
					OutComponents.Add(AC);
				}
			}
		}
	}
}

/** GeneratedActors is a TSet (5.5-5.7) or an array (5.8) of soft actor pointers with changing accessors; read by reflection. */
static void CollectPCGManagedActors(UPCGManagedResource* Resource, TArray<AActor*>& OutActors)
{
	if (!Resource)
	{
		return;
	}
	for (TFieldIterator<FProperty> It(Resource->GetClass()); It; ++It)
	{
		const FName Name = It->GetFName();
		if (Name != TEXT("GeneratedActors") && Name != TEXT("GeneratedActorsArray"))
		{
			continue;
		}
		if (const FArrayProperty* Array = CastField<FArrayProperty>(*It))
		{
			const FSoftObjectProperty* Inner = CastField<FSoftObjectProperty>(Array->Inner);
			FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Resource));
			for (int32 i = 0; Inner && i < Helper.Num(); ++i)
			{
				if (AActor* Actor = Cast<AActor>(Inner->GetPropertyValue(Helper.GetRawPtr(i)).Get()))
				{
					OutActors.AddUnique(Actor);
				}
			}
		}
		else if (const FSetProperty* Set = CastField<FSetProperty>(*It))
		{
			const FSoftObjectProperty* Inner = CastField<FSoftObjectProperty>(Set->ElementProp);
			FScriptSetHelper Helper(Set, Set->ContainerPtrToValuePtr<void>(Resource));
			for (int32 i = 0; Inner && i < Helper.GetMaxIndex(); ++i)
			{
				if (!Helper.IsValidIndex(i)) continue;
				if (AActor* Actor = Cast<AActor>(Inner->GetPropertyValue(Helper.GetElementPtr(i)).Get()))
				{
					OutActors.AddUnique(Actor);
				}
			}
		}
	}
}

static sol::table TransformToLuaTable(sol::state_view& Lua, const FTransform& Tr)
{
	sol::table T = Lua.create_table();
	sol::table L = Lua.create_table();
	L["x"] = Tr.GetLocation().X; L["y"] = Tr.GetLocation().Y; L["z"] = Tr.GetLocation().Z;
	T["location"] = L;
	const FRotator Rot = Tr.Rotator();
	sol::table R = Lua.create_table();
	R["pitch"] = Rot.Pitch; R["yaw"] = Rot.Yaw; R["roll"] = Rot.Roll;
	T["rotation"] = R;
	sol::table S = Lua.create_table();
	S["x"] = Tr.GetScale3D().X; S["y"] = Tr.GetScale3D().Y; S["z"] = Tr.GetScale3D().Z;
	T["scale"] = S;
	return T;
}

/** True when Object's class derives from the class at ClassPath (reflection only; no link dependency on the owning plugin). */
static bool IsChildOfClassPath(const UObject* Object, const TCHAR* ClassPath)
{
	if (!Object)
	{
		return false;
	}
	const UClass* Class = FindObject<UClass>(nullptr, ClassPath);
	return Class && Object->GetClass()->IsChildOf(Class);
}

/** Procedural Vegetation graphs (UProceduralVegetationGraph : UPCGGraph) are detected by class path so this module never links the PVE plugin. */
static bool IsVegetationGraph(const UPCGGraph* Graph)
{
	return IsChildOfClassPath(Graph, NSAIPCGStandalone::NonStandaloneAllowedGraphClassPath());
}

/**
 * Structured pre-check of one component before UPCGComponent::Generate. Mirrors the engine's
 * silent skips: components without bounds (PCGComponent.h:555 GetGridBounds), inactive components
 * and runtime-managed components (UPCGComponent::ShouldGenerate, PCGComponent.cpp:368-380).
 */
struct FPCGGenerateSkip
{
	FString ActorLabel;
	FString ActorPath;
	FString Component;
	FString Reason;
	FString Hint;
	bool bBoundsValid = false;
};

static bool CheckComponentBeforeGenerate(UPCGComponent* Comp, AActor* Actor, bool bRequireBounds, FPCGGenerateSkip& OutSkip)
{
	OutSkip.ActorLabel = Actor ? Actor->GetActorLabel() : FString();
	OutSkip.ActorPath = Actor ? Actor->GetPathName() : FString();
	OutSkip.Component = Comp ? Comp->GetName() : FString();
	OutSkip.bBoundsValid = Comp && Comp->GetGridBounds().IsValid;
	if (!Comp)
	{
		OutSkip.Reason = TEXT("no_component");
		return false;
	}
	if (!Comp->bActivated)
	{
		OutSkip.Reason = TEXT("not_activated");
		OutSkip.Hint = TEXT("UPCGComponent::ShouldGenerate refuses inactive components; configure_component(..., { property = { bActivated = 'True' } })");
		return false;
	}
	if (Comp->IsManagedByRuntimeGenSystem())
	{
		OutSkip.Reason = TEXT("runtime_managed");
		OutSkip.Hint = TEXT("GenerationTrigger is GenerateAtRuntime; the runtime generation scheduler owns this component. Switch to GenerateOnDemand to generate from the editor.");
		return false;
	}
	if (bRequireBounds && !OutSkip.bBoundsValid)
	{
		OutSkip.Reason = TEXT("no_bounds");
		OutSkip.Hint = TEXT("no primitive component or brush; PCGVolume from class has no brush. Add a StaticMeshComponent/BoxComponent to the host actor or use a PCG Volume placed from the editor.");
		return false;
	}
	return true;
}

static TArray<FLuaFunctionDoc> PCGDocs = {
	{
		TEXT("open_asset(path).info()"),
		TEXT("Return PCG graph metadata, grid summary, parameters, and node list. On UPCGGraphInstance assets also returns base_graph + per-parameter 'overridden' flags."),
		TEXT("local pcg = open_asset('/Game/Foo'); local i = pcg:info(); print(i.node_count)")
	},
	{
		TEXT("open_asset(path).list(type, opts?)"),
		TEXT("List PCG entries. Valid types: parameters, nodes (opts.class / opts.title / opts.recursive routed through FindNodesWithSettings/FindNodeByTitleName), node_types (opts.query), edges, grid_sizes (5.7+), tracked_selection_keys (5.7+; tracked_actor_keys is a legacy alias)."),
		TEXT("for _, n in ipairs(pcg:list('nodes', {class='PCGSurfaceSamplerSettings', recursive=true})) do print(n.title) end")
	},
	{
		TEXT("open_asset(path).configure(type, params?)"),
		TEXT("Configure graph/node/parameter/instance, or trigger recompile/prime_cache (5.7+). Parameter ops: value, rename, override (instance-only), array_append, array_clear. Instance ops: graph, copy_overrides_from."),
		TEXT("pcg:configure('parameter', { name='Density', value=1.0 }); pcg:configure('parameter', { name='Density', rename='Density2' })")
	},
	{
		TEXT("open_asset(path).add(type, params)"),
		TEXT("Add a graph user parameter. Accepts scalar types (Bool/Byte/Int32/Int64/UInt32/UInt64/Float/Double/Name/String/SoftObject) or table form {type='Enum'|'Struct'|'Object'|'Class'|'SoftObject'|'SoftClass', enum=/struct=/class=<ref>}."),
		TEXT("pcg:add('parameter', { name='Mesh', type={type='SoftObject', class='StaticMesh'} })")
	},
	{
		TEXT("open_asset(path).remove(type, params_or_name)"),
		TEXT("Remove a graph user parameter. Emits RemovedUsed/RemovedUnused so the engine cleans up any orphaned UserParameterGet nodes in the graph."),
		TEXT("pcg:remove('parameter', { name='Density' })  -- or pcg:remove('parameter', 'Density')")
	},
	{
		TEXT("open_asset(path).list(\"resources\", {actor=?, transforms=?, limit=?})"),
		TEXT("Generated managed resources of every editor-world component using this graph: per component the managed ISM components (instance_count, mesh, optional world transforms up to limit) and spawned actors, plus totals. Use after generate() to prove what a graph produced."),
		TEXT("local r = pcg:list('resources', { transforms = true, limit = 20 }); print(r.instance_count, r.items[1].resources[1].components[1].mesh)")
	},
	{
		TEXT("open_asset(path).configure(\"node\", { index=i, mesh=\"/Game/SM\", weight=1 })"),
		TEXT("Static Mesh Spawner authoring: installs the weighted mesh selector and replaces its entries with mesh/weight (or meshes={ '/Game/A', { mesh='/Game/B', weight=3 } }); append=true keeps existing entries. list('nodes')[i].meshes reads them back."),
		TEXT("pcg:configure('node', { name='Static Mesh Spawner', mesh='/Game/StarterContent/Props/SM_Rock' })")
	},
	{
		TEXT("open_asset(path).generate(force?, opts?)"),
		TEXT("Trigger UPCGComponent::Generate on all editor-world components using this graph. Returns the count of triggered components. Components the engine would silently skip are not triggered and logged as '[FAIL] generate() -> <actor>/<component> skipped: reason=no_bounds|not_activated|runtime_managed'. opts.require_bounds=false warns and triggers anyway for missing bounds."),
		TEXT("local n = pcg:generate(true, { require_bounds = true })")
	},
	{
		TEXT("open_asset(path).generate_report(force?, opts?)"),
		TEXT("Table form of generate(): {ok, triggered, total, skipped={{actor_label, actor_path, component, reason, bounds={valid}, hint}}, triggered_components={{actor_label, component}}}. opts.dry_run=true evaluates the reasons without calling Generate; opts.require_bounds (default true)."),
		TEXT("local r = pcg:generate_report(true, { dry_run = true }); for _, s in ipairs(r.skipped) do print(s.component, s.reason) end")
	},
	{
		TEXT("open_asset(path).generate_standalone(opts?)"),
		TEXT("UE 5.8+: run an Asset- or Level-usage standalone graph through the PCG execution-source API (no UPCGComponent). opts.seed (default 42). Returns a job table {id, status, graph, usage, seed}; poll pcg_generation_status(id). Standard-usage graphs are refused: set configure('graph', { GraphUsageContext='Asset' }) first."),
		TEXT("local job = pcg:generate_standalone({ seed = 7 })")
	},
	{
		TEXT("pcg_generation_status(id)"),
		TEXT("Snapshot of a standalone (or vegetation) generation job: status (running|completed|aborted|cancelled), kind, finished, elapsed_seconds, output_count, point_total, outputs[{pin, data_class, data_type, point_count, tags}], error, inspection_enabled, inspected_nodes[{node_index, title, settings_class, pin, has_data, data[], extra{}}]."),
		TEXT("local s = pcg_generation_status(job.id); if s.finished then print(s.status, s.point_total) end")
	},
	{
		TEXT("open_asset(path).info().is_vegetation"),
		TEXT("info() reports is_vegetation=true and graph_class for Procedural Vegetation graphs (UProceduralVegetationGraph : UPCGGraph, detected by class path). Open the owning ProceduralVegetation asset for the vegetation verbs (export nodes, generate, export)."),
		TEXT("if pcg:info().is_vegetation then print('PVE graph') end")
	},
	{
		TEXT("pcg_generation_cancel(id)"),
		TEXT("Cancel a running standalone generation job. Returns true when a cancel was issued; false for unknown or already finished jobs."),
		TEXT("pcg_generation_cancel(job.id)")
	},
	{
		TEXT("pcg_generation_jobs()"),
		TEXT("List retained standalone generation jobs (newest last): {items = {...}, total = n}."),
		TEXT("for _, j in ipairs(pcg_generation_jobs().items) do print(j.id, j.status) end")
	},
	{
		TEXT("_pcg_delete_node(handle)"),
		TEXT("[internal bridge] Delete a PCG editor-graph node and the underlying UPCGNode from UPCGGraph::Nodes. Invoked automatically by the core delete_node/delete_nodes globals when the graph is a PCG editor graph."),
		TEXT("-- Not called directly; use delete_node(handle) instead.")
	}
};


static sol::table OutputSummariesToTable(sol::state_view& Lua, const TArray<NSAIPCGStandalone::FOutputSummary>& Summaries)
{
	sol::table Outputs = Lua.create_table();
	int32 Index = 1;
	for (const NSAIPCGStandalone::FOutputSummary& Output : Summaries)
	{
		sol::table O = Lua.create_table();
		O["pin"] = TCHAR_TO_UTF8(*Output.Pin);
		O["data_class"] = TCHAR_TO_UTF8(*Output.DataClass);
		O["data_type"] = TCHAR_TO_UTF8(*Output.DataType);
		if (Output.PointCount >= 0)
		{
			O["point_count"] = Output.PointCount;
		}
		sol::table Tags = Lua.create_table();
		int32 TagIndex = 1;
		for (const FString& Tag : Output.Tags)
		{
			Tags[TagIndex++] = TCHAR_TO_UTF8(*Tag);
		}
		O["tags"] = Tags;
		Outputs[Index++] = O;
	}
	return Outputs;
}

namespace NSAIPCGStandalone
{
	sol::table JobSnapshotToLuaTable(sol::state_view Lua, const FJobSnapshot& Job)
	{
		sol::table T = Lua.create_table();
		T["id"] = Job.Id;
		T["status"] = TCHAR_TO_UTF8(*Job.Status);
		T["finished"] = Job.bFinished;
		T["cancel_requested"] = Job.bCancelRequested;
		T["graph"] = TCHAR_TO_UTF8(*Job.GraphPath);
		T["usage"] = TCHAR_TO_UTF8(*Job.Usage);
		T["kind"] = TCHAR_TO_UTF8(*Job.Kind);
		T["seed"] = Job.Seed;
		T["elapsed_seconds"] = Job.ElapsedSeconds;
		T["output_received"] = Job.bOutputReceived;
		T["output_count"] = Job.Outputs.Num();
		T["point_total"] = static_cast<double>(Job.PointTotal);
		if (!Job.Error.IsEmpty())
		{
			T["error"] = TCHAR_TO_UTF8(*Job.Error);
		}
		T["outputs"] = OutputSummariesToTable(Lua, Job.Outputs);
		T["inspection_enabled"] = Job.bInspectionEnabled;
		sol::table Inspected = Lua.create_table();
		int32 Index = 1;
		for (const FInspectedNodeSummary& Node : Job.InspectedNodes)
		{
			sol::table N = Lua.create_table();
			N["node_index"] = Node.NodeIndex;
			N["title"] = TCHAR_TO_UTF8(*Node.NodeTitle);
			N["settings_class"] = TCHAR_TO_UTF8(*Node.SettingsClass);
			N["pin"] = TCHAR_TO_UTF8(*Node.Pin);
			N["input_pin"] = Node.bInputPin;
			N["has_data"] = Node.bHasData;
			N["point_total"] = static_cast<double>(Node.PointTotal);
			N["data"] = OutputSummariesToTable(Lua, Node.Data);
			sol::table Extra = Lua.create_table();
			for (const TPair<FString, FString>& Pair : Node.Extra)
			{
				Extra[TCHAR_TO_UTF8(*Pair.Key)] = TCHAR_TO_UTF8(*Pair.Value);
			}
			N["extra"] = Extra;
			Inspected[Index++] = N;
		}
		T["inspected_nodes"] = Inspected;
		return T;
	}
}

#if NSAI_PCG_STANDALONE_GENERATION
static sol::table StandaloneJobToTable(sol::state_view& Lua, const NSAIPCGStandalone::FJobSnapshot& Job)
{
	return NSAIPCGStandalone::JobSnapshotToLuaTable(Lua, Job);
}
#endif

static void BindPCG(sol::state& Lua, FLuaSessionData& Session)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	// Bridge for the core delete_node / delete_nodes globals. Registered as the PCG
	// graph capability's DeleteNodeFunctionName in NSAI_PCGModule.cpp. Mirrors the
	// engine's FPCGEditor::DeleteSelectedNodes flow (PCGEditor.cpp:2459-2515): destroy
	// the editor node AND remove the underlying UPCGNode from UPCGGraph::Nodes.
	Lua.set_function("_pcg_delete_node", [&Session](const std::string& Handle, sol::this_state S) -> sol::object
	{
		FString FHandle = NeoLuaStr::ToFString(Handle);
		UEdGraphNode* Node = Session.FindNode(FHandle);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] _pcg_delete_node -> node \"%s\" not found"), *FHandle));
			return sol::lua_nil;
		}

		UPCGEditorGraphNodeBase* PCGEditorNode = Cast<UPCGEditorGraphNodeBase>(Node);
		if (!PCGEditorNode)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] _pcg_delete_node -> \"%s\" is not a UPCGEditorGraphNodeBase"), *FHandle));
			return sol::lua_nil;
		}

		UPCGNode* PCGNode = PCGEditorNode->GetPCGNode();
		UPCGGraph* PCGGraph = PCGNode ? PCGNode->GetGraph() : nullptr;
		if (!PCGGraph)
		{
			// Editor node with no backing PCG node — fall back to plain destroy so the handle clears.
			UEdGraph* EditorGraph = Node->GetGraph();
			if (EditorGraph) EditorGraph->Modify();
			Node->Modify();
			if (const UEdGraphSchema* Schema = EditorGraph ? EditorGraph->GetSchema() : nullptr)
			{
				Schema->BreakNodeLinks(*Node);
			}
			Node->DestroyNode();
			Session.Log(FString::Printf(TEXT("[OK] _pcg_delete_node(\"%s\") -> destroyed editor node (no PCGGraph backing)"), *FHandle));
			return sol::make_object(S, true);
		}

		const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Delete Node")));
		PCGGraph->Modify();
		PCGEditorNode->DestroyNode();
		PCGGraph->RemoveNode(PCGNode);
		PCGGraph->MarkPackageDirty();

		Session.Log(FString::Printf(TEXT("[OK] _pcg_delete_node(\"%s\") -> removed UPCGNode"), *FHandle));
		return sol::make_object(S, true);
	});
#endif

	// ---- Standalone graph generation jobs (UE 5.8+ PCG execution sources) ----
	Lua.set_function("pcg_generation_status", [&Session](int Id, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
#if NSAI_PCG_STANDALONE_GENERATION
		NSAIPCGStandalone::FJobSnapshot Job;
		if (!NSAIPCGStandalone::GetSnapshot(Id, Job))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] pcg_generation_status(%d) -> unknown job. Retry with an id returned by generate_standalone()."), Id));
			return sol::lua_nil;
		}
		return StandaloneJobToTable(Lua, Job);
#else
		Session.Log(TEXT("[FAIL] pcg_generation_status() -> standalone graph generation requires UE 5.8+"));
		return sol::lua_nil;
#endif
	});
	Lua.set_function("pcg_generation_cancel", [&Session](int Id, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString Error;
		const bool bOk = NSAIPCGStandalone::Cancel(Id, Error);
		if (bOk)
		{
			Session.Log(FString::Printf(TEXT("[OK] pcg_generation_cancel(%d) -> cancel requested"), Id));
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[FAIL] pcg_generation_cancel(%d) -> %s"), Id, *Error));
		}
		return sol::make_object(Lua, bOk);
	});
	Lua.set_function("pcg_generation_jobs", [](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		sol::table Result = Lua.create_table();
		sol::table Items = Lua.create_table();
		int32 Index = 1;
#if NSAI_PCG_STANDALONE_GENERATION
		for (const NSAIPCGStandalone::FJobSnapshot& Job : NSAIPCGStandalone::List())
		{
			Items[Index++] = StandaloneJobToTable(Lua, Job);
		}
#endif
		Result["items"] = Items;
		Result["total"] = Index - 1;
		Result["available"] = NSAIPCGStandalone::IsSupported();
		return Result;
	});

	Lua.set_function("_enrich_pcg", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);

		// Resolve as the interface so UPCGGraphInstance assets are accepted (the module's
		// capability predicate matches any UPCGGraphInterface). PCGGraph is the underlying
		// graph used for structural edits; GraphInterface is needed for parameter overrides
		// and Instance-specific operations (SetGraph, CopyParameterOverrides, override/reset).
		UPCGGraphInterface* GraphInterface = NeoLuaAsset::Resolve<UPCGGraphInterface>(FPath);
		if (!GraphInterface) return;
		UPCGGraphInstance* GraphInstance = Cast<UPCGGraphInstance>(GraphInterface);
		const bool bIsInstance = GraphInstance != nullptr;
		auto GetCurrentGraph = [GraphInterface]() -> UPCGGraph*
		{
			return GraphInterface ? GraphInterface->GetGraph() : nullptr;
		};
		auto LogMissingGraph = [&Session, bIsInstance](const TCHAR* Operation)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s has no base PCG graph%s"),
				Operation,
				bIsInstance ? TEXT("PCGGraphInstance") : TEXT("PCGGraphInterface"),
				bIsInstance ? TEXT(". Call configure(\"instance\", { graph=\"/Game/...\" }) first.") : TEXT(".")));
		};

		// ---- help text ----
		const char* HelpBase =
			"PCG Graph enrichment.\n"
			"Graph editing (add_node/connect/set_pin/read_graph/find_nodes/delete_node) works via existing graph tools.\n"
			"delete_node dispatches through a PCG bridge that also removes the underlying UPCGNode.\n"
			"\n"
			"Element types for list/configure:\n"
			"  parameter     — graph user parameter (density, seed, mesh refs, etc.)\n"
			"  node          — PCG runtime node with its settings\n"
			"  node_type     — available PCG settings classes\n"
			"  edge          — connections between nodes\n"
			"  grid_sizes    — generation-grid metadata (higen)\n"
			"  tracked_selection_keys — selection dependencies the graph observes\n"
			"  tracked_actor_keys     — legacy alias for tracked_selection_keys\n"
			"\n"
			"list(type):\n"
			"  list(\"parameters\")                         — all graph user parameters with values\n"
			"  list(\"nodes\")                               — all runtime nodes with settings type\n"
			"  list(\"nodes\", {class=\"PCGSurfaceSamplerSettings\", recursive=false}) — filter by settings class\n"
			"  list(\"nodes\", {title=\"My Sampler\", recursive=true})               — find by title (optionally recursive)\n"
			"  list(\"node_types\", {query=\"sampler\"})       — search available PCG settings classes\n"
			"  list(\"edges\")                               — all connections between nodes\n"
			"  list(\"components\")                          — matching editor-world components; includes generated, is_generating/is_cleaning_up/is_refreshing, and task IDs for async polling\n"
			"  list(\"resources\", {actor=?, transforms=?, limit=?}) — generated managed resources per component: ISM instance counts/meshes (+world transforms), spawned actors\n"
			"  configure(\"node\", {index=i, mesh=\"/Game/SM\", weight=1}) — Static Mesh Spawner: install the weighted selector with this mesh; meshes={...}, append=true to add more\n"
			"  list(\"grid_sizes\")                          — higen grid sizes + generation/cleanup radii (5.7+)\n"
			"  list(\"tracked_selection_keys\")               — selection keys tracked by this graph (5.7+; preferred on 5.8+)\n"
			"\n"
			"configure(type, params):\n"
			"  configure(\"parameter\", {name=\"Density\", value=5.0})   — set a graph parameter\n"
			"  configure(\"parameter\", {name=\"Density\", rename=\"NewName\"}) — rename (emits PropertyRenamed → getter nodes track)\n"
			"  configure(\"parameter\", {name=\"Tags\", array_append={\"a\",\"b\"}}) — append to an Array-typed parameter\n"
			"  configure(\"parameter\", {name=\"Tags\", array_clear=true})   — clear an Array-typed parameter\n"
			"  configure(\"node\", {index=0, PointsPerSquaredMeter=100}) — set node settings properties\n"
			"  configure(\"node\", {name=\"Surface Sampler\", Looseness=1.0}) — find node by name\n"
			"  configure(\"node\", {index=0, title=\"My Sampler\"})       — rename a node\n"
			"  configure(\"node\", {index=0, enabled=false})            — enable/disable a node\n"
			"  configure(\"node\", {index=0, x=100, y=200})             — set node position\n"
			"  configure(\"graph\", {bLandscapeUsesMetadata=false})     — set graph-level reflected property\n"
			"  configure(\"recompile\")                                  — force graph recompilation (5.7+)\n"
			"  configure(\"prime_cache\")                                — prime the graph compilation cache (5.7+)\n"
			"\n"
			"add(type, params):\n"
			"  add(\"parameter\", {name=\"Density\", type=\"Float\", value=1.0})       — add graph parameter (scalar)\n"
			"  add(\"parameter\", {name=\"Mesh\",   type={type=\"SoftObject\", class=\"StaticMesh\"}}) — soft object ref\n"
			"  add(\"parameter\", {name=\"Mode\",   type={type=\"Enum\", enum=\"/Script/PCG.EPCGHiGenGrid\"}, value=\"Grid256\"}) — enum\n"
			"  add(\"parameter\", {name=\"Offset\", type={type=\"Struct\", struct=\"Vector\"}, value={x=0,y=0,z=1}}) — struct\n"
			"  Accepted scalar types: Bool, Byte, Int32, Int64, UInt32, UInt64, Float, Double, Name, String, SoftObject\n"
			"\n"
			"remove(type, params):\n"
			"  remove(\"parameter\", {name=\"Density\"})     — remove graph parameter; getters in-graph are cleaned up automatically\n"
			"  (rename is via configure(\"parameter\", {name=\"Old\", rename=\"New\"}) — keeps downstream getters bound)\n"
			"\n"
			"Action methods:\n"
			"  info()       — summary of graph parameters, nodes, grid, and settings\n"
			"  generate()   — trigger PCG generation on all components using this graph\n"
"  generate_standalone(opts?) — UE 5.8+: run an Asset/Level-usage standalone graph without a component; returns a job; poll pcg_generation_status(id), cancel with pcg_generation_cancel(id)\n"
"  generate(force?, {require_bounds=true}) — skips components with reason=no_bounds|not_activated|runtime_managed instead of triggering silently-skipped work\n"
"  generate_report(force?, {require_bounds=true, dry_run=false}) — same as generate() but returns {triggered, skipped={{reason, hint}}}\n";
		const char* HelpInstance =
			"\nGraph-instance overrides (this is a UPCGGraphInstance):\n"
			"  configure(\"instance\", {graph=\"/Game/Path/BaseGraph\"})           — re-point the base graph\n"
			"  configure(\"instance\", {copy_overrides_from=\"/Game/Path/Other\"}) — copy overrides from another interface\n"
			"  configure(\"parameter\", {name=\"Density\", value=1.0, override=true})  — mark a param overridden\n"
			"  configure(\"parameter\", {name=\"Density\", override=false})             — reset to base value\n";
		FString HelpText = UTF8_TO_TCHAR(HelpBase);
		if (bIsInstance) HelpText += UTF8_TO_TCHAR(HelpInstance);
		HelpText += NSAIPCGInterops::HelpText();
		AssetObj["_help_text"] = TCHAR_TO_UTF8(*HelpText);

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [GetCurrentGraph, GraphInterface, GraphInstance, bIsInstance, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			sol::table Result = Lua.create_table();
			UPCGGraph* PCGGraph = GetCurrentGraph();

			Result["name"] = TCHAR_TO_UTF8(*GraphInterface->GetName());
			Result["path"] = TCHAR_TO_UTF8(*GraphInterface->GetPathName());
			Result["is_instance"] = bIsInstance;
			Result["has_base_graph"] = PCGGraph != nullptr;
			// Procedural Vegetation graphs are UPCGGraph subclasses; report them by class path (no PVE link).
			Result["is_vegetation"] = IsVegetationGraph(PCGGraph);
			if (PCGGraph)
			{
				Result["graph_class"] = TCHAR_TO_UTF8(*PCGGraph->GetClass()->GetName());
			}
			if (bIsInstance && GraphInstance && GraphInstance->Graph)
			{
				Result["base_graph"] = TCHAR_TO_UTF8(*GraphInstance->Graph->GetPathName());
			}

			// Graph settings (read from underlying UPCGGraph, not the instance)
			if (PCGGraph)
			{
				Result["hierarchical_generation"] = PCGGraph->IsHierarchicalGenerationEnabled();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
				Result["use_2d_grid"] = PCGGraph->Use2DGrid();
#endif
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				Result["has_default_constructed_inputs"] = PCGGraph->HasDefaultConstructedInputs();
#endif
#if WITH_EDITOR && (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8))
				Result["has_parameter_hierarchy"] = GraphInterface->GetUserParameterHierarchyRoot() != nullptr;
#endif
#if NSAI_PCG_STANDALONE_GENERATION
				Result["graph_usage"] = TCHAR_TO_UTF8(*StaticEnum<EPCGGraphUsage>()->GetNameStringByValue(static_cast<int64>(GraphInterface->GetGraphUsage())));
				Result["is_standalone"] = GraphInterface->IsStandaloneGraph();
				Result["standalone_generation_available"] = true;
#else
				Result["standalone_generation_available"] = false;
#endif

#if WITH_EDITORONLY_DATA
				if (!PCGGraph->Category.IsEmpty())
					Result["category"] = TCHAR_TO_UTF8(*PCGGraph->Category.ToString());
				if (!PCGGraph->Description.IsEmpty())
					Result["description"] = TCHAR_TO_UTF8(*PCGGraph->Description.ToString());
#endif

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			// Grid summary (higen metadata) — one public call pair per node is expensive,
			// so here we just expose the whole-graph aggregate; per-node grid is in list("grid_sizes").
			// 5.7+ only: grid size queries became public enough for binding exposure.
				{
					sol::table Grid = Lua.create_table();
					Grid["exponential"] = GetPCGGridExponentialCompat(PCGGraph);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					Grid["multiplier"] = PCGGraph->GetGridSizeMultiplier();
#endif
					PCGHiGenGrid::FSizeArray Sizes;
					bool bHasUnbounded = false;
					PCGGraph->GetGridSizes(Sizes, bHasUnbounded);
					sol::table SizesT = Lua.create_table();
					for (int32 i = 0; i < Sizes.Num(); i++) SizesT[i + 1] = static_cast<int>(Sizes[i]);
					Grid["sizes"] = SizesT;
					Grid["has_unbounded"] = bHasUnbounded;
					Result["grid"] = Grid;
				}
#endif
			}

			// Parameters — use the interface so an instance shows its override bag
			// (UPCGGraphInstance::GetUserParametersStruct returns &ParametersOverrides.Parameters).
			const FInstancedPropertyBag* UserParams = GraphInterface->GetUserParametersStruct();
			int32 ParamCount = UserParams ? UserParams->GetNumPropertiesInBag() : 0;
			Result["parameter_count"] = ParamCount;

			if (UserParams && ParamCount > 0)
			{
				sol::table ParamsTable = Lua.create_table();
				const UPropertyBag* BagStruct = UserParams->GetPropertyBagStruct();
				if (BagStruct)
				{
					TConstArrayView<FPropertyBagPropertyDesc> Descs = BagStruct->GetPropertyDescs();
					for (int32 i = 0; i < Descs.Num(); i++)
					{
						const FPropertyBagPropertyDesc& Desc = Descs[i];
						sol::table Entry = Lua.create_table();
						Entry["name"] = TCHAR_TO_UTF8(*Desc.Name.ToString());
						Entry["type"] = PropertyBagTypeToString(Desc.ValueType);
						Entry["value"] = TCHAR_TO_UTF8(*GetParameterValueAsString(*UserParams, Desc));
#if WITH_EDITORONLY_DATA
						if (Desc.MetaData.Num() > 0)
						{
							sol::table Metadata = Lua.create_table();
							for (int32 MetaIdx = 0; MetaIdx < Desc.MetaData.Num(); MetaIdx++)
							{
								const FPropertyBagPropertyDescMetaData& Meta = Desc.MetaData[MetaIdx];
								Metadata[TCHAR_TO_UTF8(*Meta.Key.ToString())] = TCHAR_TO_UTF8(*Meta.Value);
							}
							Entry["metadata"] = Metadata;
						}
#endif
						if (bIsInstance)
						{
							Entry["overridden"] = GraphInterface->IsGraphParameterOverridden(Desc.Name);
						}
						ParamsTable[i + 1] = Entry;
					}
				}
				Result["parameters"] = ParamsTable;
			}

			// Nodes
			TArray<UPCGNode*> Nodes;
			if (PCGGraph)
			{
				Nodes = PCGGraph->GetNodes();
			}
			Result["node_count"] = static_cast<int>(Nodes.Num());

			sol::table NodesTable = Lua.create_table();
			for (int32 i = 0; i < Nodes.Num(); i++)
			{
				const UPCGNode* Node = Nodes[i];
				if (!Node) continue;

				sol::table Entry = Lua.create_table();
				Entry["index"] = i;
				Entry["title"] = TCHAR_TO_UTF8(*Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());

				UPCGSettings* Settings = Node->GetSettings();
				if (Settings)
				{
					Entry["settings_class"] = TCHAR_TO_UTF8(*Settings->GetClass()->GetName());
					Entry["enabled"] = Settings->bEnabled;
					Entry["debug"] = Settings->bDebug;
					// Subgraph nodes hold a per-node UPCGGraphInstance; expose the graph it wraps.
					if (const UPCGBaseSubgraphSettings* Subgraph = Cast<UPCGBaseSubgraphSettings>(Settings))
					{
						if (const UPCGGraph* Bound = Subgraph->GetSubgraph())
						{
							Entry["subgraph"] = TCHAR_TO_UTF8(*Bound->GetPathName());
						}
					}
				}

				if (Node->HasAuthoredTitle())
				{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
					Entry["authored_title"] = TCHAR_TO_UTF8(*Node->GetAuthoredTitleName().ToString());
#else
					Entry["authored_title"] = TCHAR_TO_UTF8(*Node->NodeTitle.ToString());
#endif
				}

#if WITH_EDITOR
				int32 PosX = 0, PosY = 0;
				Node->GetNodePosition(PosX, PosY);
				Entry["x"] = PosX;
				Entry["y"] = PosY;
#endif

#if WITH_EDITORONLY_DATA
				if (!Node->NodeComment.IsEmpty())
					Entry["comment"] = TCHAR_TO_UTF8(*Node->NodeComment);
#endif

				// Pins
				const TArray<TObjectPtr<UPCGPin>>& InputPins = Node->GetInputPins();
				const TArray<TObjectPtr<UPCGPin>>& OutputPins = Node->GetOutputPins();
				Entry["input_pin_count"] = static_cast<int>(InputPins.Num());
				Entry["output_pin_count"] = static_cast<int>(OutputPins.Num());

				NodesTable[i + 1] = Entry;
			}
			Result["nodes"] = NodesTable;

			Session.Log(FString::Printf(TEXT("[OK] info() -> %s%s, %d params, %d nodes"),
				*GraphInterface->GetName(), bIsInstance ? TEXT(" (instance)") : TEXT(""), ParamCount, Nodes.Num()));
			return Result;
		});

		// ================================================================
		// list(type, params?)
		// ================================================================
		AssetObj.set_function("list", [GetCurrentGraph, LogMissingGraph, GraphInterface, bIsInstance, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));
			UPCGGraph* PCGGraph = GetCurrentGraph();

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			// ---- list("parameters") ----
			if (FType.Equals(TEXT("parameters"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("params"), ESearchCase::IgnoreCase))
			{
				const FInstancedPropertyBag* UserParams = GraphInterface->GetUserParametersStruct();
				if (!UserParams || UserParams->GetNumPropertiesInBag() == 0)
				{
					Session.Log(TEXT("[OK] list(\"parameters\") -> 0 parameters"));
					return sol::make_object(Lua, Lua.create_table());
				}

				sol::table Result = Lua.create_table();
				const UPropertyBag* BagStruct = UserParams->GetPropertyBagStruct();
				if (BagStruct)
				{
					TConstArrayView<FPropertyBagPropertyDesc> Descs = BagStruct->GetPropertyDescs();
					for (int32 i = 0; i < Descs.Num(); i++)
					{
						const FPropertyBagPropertyDesc& Desc = Descs[i];
						sol::table Entry = Lua.create_table();
						Entry["name"] = TCHAR_TO_UTF8(*Desc.Name.ToString());
						Entry["type"] = PropertyBagTypeToString(Desc.ValueType);
						Entry["value"] = TCHAR_TO_UTF8(*GetParameterValueAsString(*UserParams, Desc));
#if WITH_EDITORONLY_DATA
						if (Desc.MetaData.Num() > 0)
						{
							sol::table Metadata = Lua.create_table();
							for (int32 MetaIdx = 0; MetaIdx < Desc.MetaData.Num(); MetaIdx++)
							{
								const FPropertyBagPropertyDescMetaData& Meta = Desc.MetaData[MetaIdx];
								Metadata[TCHAR_TO_UTF8(*Meta.Key.ToString())] = TCHAR_TO_UTF8(*Meta.Value);
							}
							Entry["metadata"] = Metadata;
						}
#endif

						if (Desc.ValueTypeObject)
						{
							Entry["value_type_object"] = TCHAR_TO_UTF8(*Desc.ValueTypeObject->GetPathName());
						}
						if (bIsInstance)
						{
							Entry["overridden"] = GraphInterface->IsGraphParameterOverridden(Desc.Name);
						}

						Result[i + 1] = Entry;
					}
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"parameters\") -> %d"), UserParams->GetNumPropertiesInBag()));
				return Result;
			}

			// ---- list("resources", {actor=?, transforms=?, limit=?}) — generated managed resources ----
			if (FType.Equals(TEXT("resources"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("generated"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"resources\")"));
					return sol::lua_nil;
				}
				if (!GEditor || !GEditor->GetEditorWorldContext().World())
				{
					Session.Log(TEXT("[FAIL] list(\"resources\") -> no editor world"));
					return sol::lua_nil;
				}
				UWorld* World = GEditor->GetEditorWorldContext().World();
				UPCGGraphInstance* GraphInstance = Cast<UPCGGraphInstance>(GraphInterface);
				FString ActorFilter;
				bool bTransforms = false;
				int32 Limit = 32;
				if (Params.has_value())
				{
					sol::table P = Params.value();
					ActorFilter = NeoLuaStr::ToFString(P.get_or<std::string>("actor", ""));
					bTransforms = P.get_or("transforms", false);
					Limit = FMath::Clamp(P.get_or("limit", 32), 1, 4096);
				}
				sol::table Result = Lua.create_table();
				sol::table Items = Lua.create_table();
				int32 Index = 1;
				int64 TotalInstances = 0;
				int32 TotalActors = 0;
				int32 TotalDynamicMeshes = 0;
				int32 TotalModifiers = 0;
				for (TActorIterator<AActor> It(World); It; ++It)
				{
					AActor* Actor = *It;
					if (!Actor) continue;
					if (!ActorFilter.IsEmpty() && !Actor->GetName().Equals(ActorFilter) && !Actor->GetActorLabel().Equals(ActorFilter) && !Actor->GetPathName().Equals(ActorFilter)) continue;
					TArray<UPCGComponent*> Comps;
					Actor->GetComponents<UPCGComponent>(Comps);
					for (UPCGComponent* Comp : Comps)
					{
						if (!Comp) continue;
						const bool bMatches = bIsInstance ? (Comp->GetGraphInstance() == GraphInstance) : (Comp->GetGraph() == PCGGraph);
						if (!bMatches) continue;
						sol::table Entry = Lua.create_table();
						Entry["actor_name"] = TCHAR_TO_UTF8(*Actor->GetName());
						Entry["actor_label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
						Entry["actor_path"] = TCHAR_TO_UTF8(*Actor->GetPathName());
						Entry["component_name"] = TCHAR_TO_UTF8(*Comp->GetName());
						Entry["generated"] = Comp->bGenerated;
						Entry["is_generating"] = Comp->IsGenerating();
						sol::table Resources = Lua.create_table();
						int32 RIdx = 1;
						int64 CompInstances = 0;
						int32 CompActors = 0;
						int32 CompDynamicMeshes = 0;
						int32 CompModifiers = 0;
						ForEachPCGManagedResourceCompat(Comp, [&](UPCGManagedResource* Resource)
						{
							if (!Resource) return;
							sol::table R = Lua.create_table();
							R["class"] = TCHAR_TO_UTF8(*Resource->GetClass()->GetName());
							if (Cast<UPCGManagedComponentBase>(Resource))
							{
								sol::table CompsT = Lua.create_table();
								int32 CIdx = 1;
								TArray<UActorComponent*> ManagedComponents;
								CollectPCGManagedComponents(Resource, ManagedComponents);
								for (UActorComponent* AC : ManagedComponents)
								{
									if (!AC) continue;
									sol::table CT = Lua.create_table();
									CT["class"] = TCHAR_TO_UTF8(*AC->GetClass()->GetName());
									CT["path"] = TCHAR_TO_UTF8(*AC->GetPathName());
									if (UInstancedStaticMeshComponent* ISM = Cast<UInstancedStaticMeshComponent>(AC))
									{
										const int32 Count = ISM->GetInstanceCount();
										CT["instance_count"] = Count;
										CompInstances += Count;
										if (ISM->GetStaticMesh())
										{
											CT["mesh"] = TCHAR_TO_UTF8(*ISM->GetStaticMesh()->GetPathName());
										}
										if (bTransforms)
										{
											sol::table TT = Lua.create_table();
											int32 TIdx = 1;
											for (int32 i = 0; i < Count && TIdx <= Limit; ++i)
											{
												FTransform Tr;
												if (ISM->GetInstanceTransform(i, Tr, /*bWorldSpace=*/true))
												{
													TT[TIdx++] = TransformToLuaTable(Lua, Tr);
												}
											}
											CT["transforms"] = TT;
										}
									}
									else if (IsChildOfClassPath(AC, TEXT("/Script/GeometryFramework.DynamicMeshComponent")))
									{
										// Spawn Dynamic Mesh (PCGGeometryScriptInterop) creates UPCGDynamicMeshManagedComponent
										// resources owning a UDynamicMeshComponent; detected by class path (no GeometryFramework link).
										CT["dynamic_mesh"] = true;
										if (const USceneComponent* SC = Cast<USceneComponent>(AC))
										{
											const FBoxSphereBounds B = SC->Bounds;
											sol::table BT = Lua.create_table();
											sol::table Origin = Lua.create_table();
											Origin["x"] = B.Origin.X; Origin["y"] = B.Origin.Y; Origin["z"] = B.Origin.Z;
											BT["origin"] = Origin;
											sol::table Extent = Lua.create_table();
											Extent["x"] = B.BoxExtent.X; Extent["y"] = B.BoxExtent.Y; Extent["z"] = B.BoxExtent.Z;
											BT["extent"] = Extent;
											CT["bounds"] = BT;
										}
										++CompDynamicMeshes;
									}
									else if (Resource->GetClass()->GetName().Contains(TEXT("Modifier")) || AC->GetClass()->GetName().Contains(TEXT("Modifier")))
									{
										// PCGMeshPartitionInterop: MeshPartition Write / Projection Spawner spawn managed
										// modifier components on the terrain. The managed resources are
										// UPCGManagedPatchModifier (PCGManagedMeshPartitionPatchModifier.h:46-47, private header,
										// owns a UInstancedPatchModifier) and UPCGManagedInstancedProjectionModifier
										// (PCGManagedMeshPartitionInstancedProjectionModifier.h:19-20), both : UPCGManagedComponent;
										// the spawned components are USimpleWriteModifier / UProjectMeshLayersModifier
										// (MeshPartitionSimpleWriteModifier.h:49, MeshPartitionProjectSculptLayersModifier.h:86).
										// Neither class is exported, so detection is by class-name substring on either side.
										CT["modifier"] = true;
										CT["resource_class"] = TCHAR_TO_UTF8(*Resource->GetClass()->GetName());
										CT["modifier_class"] = TCHAR_TO_UTF8(*AC->GetClass()->GetName());
										if (const AActor* Owner = AC->GetOwner())
										{
											CT["owner_label"] = TCHAR_TO_UTF8(*Owner->GetActorLabel());
											CT["owner_path"] = TCHAR_TO_UTF8(*Owner->GetPathName());
										}
										++CompModifiers;
									}
									CompsT[CIdx++] = CT;
								}
								R["components"] = CompsT;
							}
							if (Cast<UPCGManagedActors>(Resource))
							{
								sol::table AT = Lua.create_table();
								int32 AIdx = 1;
								TArray<AActor*> GeneratedActors;
								CollectPCGManagedActors(Resource, GeneratedActors);
								for (AActor* Generated : GeneratedActors)
								{
									AT[AIdx++] = TCHAR_TO_UTF8(*Generated->GetPathName());
									++CompActors;
								}
								R["actors"] = AT;
							}
							Resources[RIdx++] = R;
						});
						Entry["resources"] = Resources;
						Entry["resource_count"] = RIdx - 1;
						Entry["instance_count"] = static_cast<double>(CompInstances);
						Entry["generated_actor_count"] = CompActors;
						Entry["dynamic_mesh_count"] = CompDynamicMeshes;
						Entry["modifier_count"] = CompModifiers;
						Items[Index++] = Entry;
						TotalInstances += CompInstances;
						TotalActors += CompActors;
						TotalDynamicMeshes += CompDynamicMeshes;
						TotalModifiers += CompModifiers;
					}
				}
				Result["items"] = Items;
				Result["total"] = Index - 1;
				Result["instance_count"] = static_cast<double>(TotalInstances);
				Result["generated_actor_count"] = TotalActors;
				Result["dynamic_mesh_count"] = TotalDynamicMeshes;
				Result["modifier_count"] = TotalModifiers;
				Session.Log(FString::Printf(TEXT("[OK] list(\"resources\") -> %d components, %lld instances, %d generated actors, %d dynamic meshes, %d modifiers"), Index - 1, TotalInstances, TotalActors, TotalDynamicMeshes, TotalModifiers));
				return Result;
			}

			// ---- list("components") ----
			if (FType.Equals(TEXT("components"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("component"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"components\")"));
					return sol::lua_nil;
				}

				if (!GEditor)
				{
					Session.Log(TEXT("[FAIL] list(\"components\") -> no editor available"));
					return sol::lua_nil;
				}

				UWorld* World = GEditor->GetEditorWorldContext().World();
				if (!World)
				{
					Session.Log(TEXT("[FAIL] list(\"components\") -> no editor world"));
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (TActorIterator<AActor> It(World); It; ++It)
				{
					AActor* Actor = *It;
					if (!Actor) continue;

					TArray<UPCGComponent*> PCGComponents;
					Actor->GetComponents<UPCGComponent>(PCGComponents);
					for (UPCGComponent* Comp : PCGComponents)
					{
						if (!Comp) continue;

						const bool bMatches = bIsInstance
							? (Comp->GetGraphInstance() == GraphInterface)
							: (Comp->GetGraph() == PCGGraph);
						if (!bMatches) continue;

						sol::table Entry = Lua.create_table();
						Entry["actor_name"] = TCHAR_TO_UTF8(*Actor->GetName());
#if WITH_EDITOR
						Entry["actor_label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
#endif
						Entry["component_name"] = TCHAR_TO_UTF8(*Comp->GetName());
						Entry["component_class"] = TCHAR_TO_UTF8(*Comp->GetClass()->GetName());
						Entry["seed"] = Comp->Seed;
						Entry["activated"] = Comp->bActivated;
						Entry["is_partitioned"] = Comp->bIsComponentPartitioned;
						Entry["generated"] = Comp->bGenerated;
						// bGenerated alone cannot prove that a forced regeneration has
						// finished: it may remain true while a later generation task is
						// still running. Expose the engine's task-backed state so callers
						// can poll for a fresh asynchronous completion.
						Entry["is_generating"] = Comp->IsGenerating();
						Entry["is_cleaning_up"] = Comp->IsCleaningUp();
						const FPCGTaskId GenerationTaskId = Comp->GetGenerationTaskId();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
						const FPCGTaskId CleanupTaskId = Comp->GetCleanupTaskId();
						Entry["cleanup_task_id_available"] = true;
#else
						// UE 5.6 and 5.7 export IsCleaningUp but keep
						// CurrentCleanupTask private and expose no task-id
						// accessor. Do not bypass that engine boundary.
						Entry["cleanup_task_id_available"] = false;
#endif
						Entry["generation_task_id"] = GenerationTaskId == InvalidPCGTaskId
							? ""
							: TCHAR_TO_UTF8(*LexToString(GenerationTaskId));
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
						// UPCGComponent::GetCleanupTaskId exists only in UE 5.8+; older
						// engines expose is_cleaning_up but no task-id accessor, so the
						// field is omitted there rather than fabricated.
						Entry["cleanup_task_id"] = CleanupTaskId == InvalidPCGTaskId
							? ""
							: TCHAR_TO_UTF8(*LexToString(CleanupTaskId));
#endif
						Entry["input_type"] = TCHAR_TO_UTF8(*StaticEnum<EPCGComponentInput>()->GetNameStringByValue(static_cast<int64>(Comp->InputType)));
						Entry["parse_actor_components"] = Comp->bParseActorComponents;
						Entry["generation_trigger"] = TCHAR_TO_UTF8(*StaticEnum<EPCGComponentGenerationTrigger>()->GetNameStringByValue(static_cast<int64>(Comp->GenerationTrigger)));
						Entry["generate_on_drop_when_on_demand"] = Comp->bGenerateOnDropWhenTriggerOnDemand;
						Entry["graph_path"] = Comp->GetGraph() ? TCHAR_TO_UTF8(*Comp->GetGraph()->GetPathName()) : "";
						Entry["graph_instance_path"] = Comp->GetGraphInstance() ? TCHAR_TO_UTF8(*Comp->GetGraphInstance()->GetPathName()) : "";
#if WITH_EDITORONLY_DATA
							Entry["regenerate_in_editor"] = Comp->bRegenerateInEditor;
							Entry["only_track_itself"] = Comp->bOnlyTrackItself;
							Entry["ignore_landscape_tracking"] = Comp->bIgnoreLandscapeTracking;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
							Entry["tracking_priority"] = Comp->TrackingPriority;
#endif
#endif
#if WITH_EDITOR
						Entry["is_refreshing"] = Comp->IsRefreshInProgress();
#endif

						Result[Idx++] = Entry;
					}
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"components\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("nodes", { class?, title?, recursive? }) ----
			// Optional filters route through engine's typed finders:
			//   class     — UPCGGraph::FindNodesWithSettings(TSubclassOf<UPCGSettingsInterface>, bRecursive)
			//   title     — UPCGGraph::FindNodeByTitleName(FName, bRecursive, OptionalClass)
			//   recursive — walks subgraphs via ForEachNodeRecursively / FindNode*..(recursive=true)
			if (FType.Equals(TEXT("nodes"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("node"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"nodes\")"));
					return sol::lua_nil;
				}
				// ----- Resolve filter options -----
				FString FilterClass;
				FString FilterTitle;
				bool bRecursive = false;
				if (Params.has_value())
				{
					const sol::table P = Params.value();
					FilterClass = NeoLuaStr::ToFString(P.get_or<std::string>("class", ""));
					FilterTitle = NeoLuaStr::ToFString(P.get_or<std::string>("title", ""));
					bRecursive = P.get_or("recursive", false);
				}

				// Resolve settings class filter (if any) — try FQN first, fall back to short name.
				UClass* FilterSettingsClass = nullptr;
				if (!FilterClass.IsEmpty())
				{
					FilterSettingsClass = FindObject<UClass>(nullptr, *FilterClass);
					if (!FilterSettingsClass)
					{
						for (TObjectIterator<UClass> It; It; ++It)
						{
							if (It->GetName().Equals(FilterClass, ESearchCase::IgnoreCase))
							{
								FilterSettingsClass = *It;
								break;
							}
						}
					}
					if (!FilterSettingsClass || !FilterSettingsClass->IsChildOf(UPCGSettingsInterface::StaticClass()))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] list(\"nodes\", class=%s) -> not a UPCGSettingsInterface subclass. Use list(\"node_types\") to discover valid class names."), *FilterClass));
						return sol::lua_nil;
					}
				}

				// ----- Collect candidates -----
				TArray<UPCGNode*> Candidates;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				if (FilterSettingsClass)
				{
					Candidates = PCGGraph->FindNodesWithSettings(FilterSettingsClass, bRecursive);
				}
				else if (!FilterTitle.IsEmpty())
				{
					if (UPCGNode* Found = PCGGraph->FindNodeByTitleName(FName(*FilterTitle), bRecursive))
					{
						Candidates.Add(Found);
					}
				}
				else if (bRecursive)
				{
					PCGGraph->ForEachNodeRecursively([&Candidates](UPCGNode* N) { if (N) Candidates.Add(N); return true; });
				}
				else
				{
					Candidates = PCGGraph->GetNodes();
				}
#else
				// Pre-5.7: FindNodesWithSettings / FindNodeByTitleName / ForEachNodeRecursively
				// not exposed. Fall back to a flat scan over direct nodes with manual filtering.
				const TArray<UPCGNode*>& AllNodes = PCGGraph->GetNodes();
				if (FilterSettingsClass)
				{
					for (UPCGNode* N : AllNodes)
					{
						if (!N) continue;
						const UPCGSettingsInterface* SI = N->GetSettingsInterface();
						if (SI && SI->GetClass()->IsChildOf(FilterSettingsClass))
						{
							Candidates.Add(N);
						}
					}
				}
				else if (!FilterTitle.IsEmpty())
				{
					for (UPCGNode* N : AllNodes)
					{
						if (N && N->GetFName() == FName(*FilterTitle))
						{
							Candidates.Add(N);
							break;
						}
					}
				}
				else
				{
					Candidates = AllNodes;
				}
				(void)bRecursive; // no recursive walk on pre-5.7
#endif

				// ----- Build entries. "index" preserves the original UPCGGraph::Nodes index
				// so configure("node", {index=N, ...}) still works. Subgraph-nested nodes get
				// index=-1 and in_subgraph=true. -----
				const TArray<UPCGNode*>& DirectNodes = PCGGraph->GetNodes();
				sol::table Result = Lua.create_table();
				int32 ResultIdx = 1;

				for (UPCGNode* Node : Candidates)
				{
					if (!Node) continue;

					sol::table Entry = Lua.create_table();
					const int32 DirectIndex = DirectNodes.IndexOfByKey(Node);
					Entry["index"] = DirectIndex;
					Entry["in_subgraph"] = (DirectIndex == INDEX_NONE);
					Entry["title"] = TCHAR_TO_UTF8(*Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());

					UPCGSettings* Settings = Node->GetSettings();
					if (Settings)
					{
						Entry["settings_class"] = TCHAR_TO_UTF8(*Settings->GetClass()->GetName());
						Entry["enabled"] = Settings->bEnabled;
						Entry["debug"] = Settings->bDebug;
						if (const UPCGBaseSubgraphSettings* Subgraph = Cast<UPCGBaseSubgraphSettings>(Settings))
						{
							if (const UPCGGraph* Bound = Subgraph->GetSubgraph())
							{
								Entry["subgraph"] = TCHAR_TO_UTF8(*Bound->GetPathName());
							}
						}
						Entry["properties"] = GetSettingsProperties(Settings, Lua);
						if (const UPCGStaticMeshSpawnerSettings* Spawner = Cast<UPCGStaticMeshSpawnerSettings>(Settings))
						{
							Entry["meshes"] = DescribeSpawnerMeshes(Spawner, Lua);
						}
					}

#if WITH_EDITOR
					int32 PosX = 0, PosY = 0;
					Node->GetNodePosition(PosX, PosY);
					Entry["x"] = PosX;
					Entry["y"] = PosY;
#endif

#if WITH_EDITORONLY_DATA
					if (!Node->NodeComment.IsEmpty())
						Entry["comment"] = TCHAR_TO_UTF8(*Node->NodeComment);
#endif

					// Input pins
					sol::table InPins = Lua.create_table();
					const TArray<TObjectPtr<UPCGPin>>& InputPins = Node->GetInputPins();
					for (int32 p = 0; p < InputPins.Num(); p++)
					{
						if (!InputPins[p]) continue;
						sol::table PinEntry = Lua.create_table();
						PinEntry["label"] = TCHAR_TO_UTF8(*InputPins[p]->Properties.Label.ToString());
						PinEntry["connected"] = Node->IsInputPinConnected(InputPins[p]->Properties.Label);
						InPins[p + 1] = PinEntry;
					}
					Entry["input_pins"] = InPins;

					// Output pins
					sol::table OutPins = Lua.create_table();
					const TArray<TObjectPtr<UPCGPin>>& OutputPins = Node->GetOutputPins();
					for (int32 p = 0; p < OutputPins.Num(); p++)
					{
						if (!OutputPins[p]) continue;
						sol::table PinEntry = Lua.create_table();
						PinEntry["label"] = TCHAR_TO_UTF8(*OutputPins[p]->Properties.Label.ToString());
						PinEntry["connected"] = Node->IsOutputPinConnected(OutputPins[p]->Properties.Label);
						OutPins[p + 1] = PinEntry;
					}
					Entry["output_pins"] = OutPins;

					Result[ResultIdx++] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"nodes\")%s%s%s -> %d"),
					FilterSettingsClass ? *FString::Printf(TEXT(" class=%s"), *FilterSettingsClass->GetName()) : TEXT(""),
					!FilterTitle.IsEmpty() ? *FString::Printf(TEXT(" title=%s"), *FilterTitle) : TEXT(""),
					bRecursive ? TEXT(" recursive") : TEXT(""),
					ResultIdx - 1));
				return Result;
			}

			// ---- list("node_types", {query="sampler"}) ----
			if (FType.Equals(TEXT("node_types"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("node_type"), ESearchCase::IgnoreCase))
			{
				FString Query;
				if (Params.has_value())
				{
					std::string QueryStr = Params.value().get_or<std::string>("query", "");
					Query = NeoLuaStr::ToFString(QueryStr);
				}

				TArray<UClass*> DerivedClasses;
				GetDerivedClasses(UPCGSettings::StaticClass(), DerivedClasses);

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (UClass* Cls : DerivedClasses)
				{
					if (Cls->HasAnyClassFlags(CLASS_Abstract)) continue;

					FString ClassName = Cls->GetName();
					FString DisplayName = ClassName;
					DisplayName.RemoveFromStart(TEXT("PCG"));
					DisplayName.RemoveFromEnd(TEXT("Settings"));
					if (const UPCGSettings* SettingsCDO = Cast<UPCGSettings>(Cls->GetDefaultObject()))
					{
						const FString DefaultNodeTitle = SettingsCDO->GetDefaultNodeTitle().ToString();
						if (!DefaultNodeTitle.IsEmpty() && !DefaultNodeTitle.Equals(TEXT("None"), ESearchCase::IgnoreCase))
						{
							DisplayName = DefaultNodeTitle;
						}
					}

					// Apply query filter
					if (!Query.IsEmpty())
					{
						if (!ClassName.Contains(Query, ESearchCase::IgnoreCase) &&
							!DisplayName.Contains(Query, ESearchCase::IgnoreCase))
						{
							continue;
						}
					}

					sol::table Entry = Lua.create_table();
					Entry["class_name"] = TCHAR_TO_UTF8(*ClassName);
					Entry["display_name"] = TCHAR_TO_UTF8(*DisplayName);

#if WITH_EDITOR
					FString Tooltip = Cls->GetMetaData(TEXT("ToolTip"));
					if (!Tooltip.IsEmpty())
					{
						if (Tooltip.Len() > 150) Tooltip = Tooltip.Left(147) + TEXT("...");
						Entry["description"] = TCHAR_TO_UTF8(*Tooltip);
					}
#endif

					Result[Idx++] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"node_types\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("edges") ----
			if (FType.Equals(TEXT("edges"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("edge"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"edges\")"));
					return sol::lua_nil;
				}
				const TArray<UPCGNode*>& Nodes = PCGGraph->GetNodes();
				sol::table Result = Lua.create_table();
				int32 Idx = 1;

				// Also include input/output nodes
				TArray<UPCGNode*> AllNodes;
				if (PCGGraph->GetInputNode()) AllNodes.Add(PCGGraph->GetInputNode());
				if (PCGGraph->GetOutputNode()) AllNodes.Add(PCGGraph->GetOutputNode());
				AllNodes.Append(Nodes);

				for (UPCGNode* Node : AllNodes)
				{
					if (!Node) continue;

					for (const TObjectPtr<UPCGPin>& OutPin : Node->GetOutputPins())
					{
						if (!OutPin) continue;

						for (const TObjectPtr<UPCGEdge>& Edge : OutPin->Edges)
						{
							if (!Edge || !Edge->IsValid()) continue;
							UPCGPin* TargetPin = Edge->GetOtherPin(OutPin);
							if (!TargetPin || !TargetPin->Node) continue;

							sol::table Entry = Lua.create_table();
							Entry["from_node"] = TCHAR_TO_UTF8(*Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());
							Entry["from_pin"] = TCHAR_TO_UTF8(*OutPin->Properties.Label.ToString());
							Entry["to_node"] = TCHAR_TO_UTF8(*TargetPin->Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());
							Entry["to_pin"] = TCHAR_TO_UTF8(*TargetPin->Properties.Label.ToString());
							Result[Idx++] = Entry;
						}
					}
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"edges\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("grid_sizes") ----
			if (FType.Equals(TEXT("grid_sizes"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("grid"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"grid_sizes\")"));
					return sol::lua_nil;
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				sol::table Result = Lua.create_table();
				Result["exponential"] = GetPCGGridExponentialCompat(PCGGraph);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
				Result["multiplier"] = PCGGraph->GetGridSizeMultiplier();
#endif

				PCGHiGenGrid::FSizeArray Sizes;
				bool bHasUnbounded = false;
				PCGGraph->GetGridSizes(Sizes, bHasUnbounded);
				Result["has_unbounded"] = bHasUnbounded;

				sol::table SizeEntries = Lua.create_table();
				for (int32 i = 0; i < Sizes.Num(); i++)
				{
					const uint32 Size = Sizes[i];
					sol::table Entry = Lua.create_table();
					Entry["size"] = static_cast<int>(Size);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					Entry["generation_radius"] = PCGGraph->GetGridGenerationRadiusFromGrid(Size);
					Entry["cleanup_radius"]    = PCGGraph->GetGridCleanupRadiusFromGrid(Size);
#else
					EPCGHiGenGrid Grid = PCGHiGenGrid::GridSizeToGrid(Size);
					Entry["generation_radius"] = PCGGraph->GetGridGenerationRadiusFromGrid(Grid);
					Entry["cleanup_radius"]    = PCGGraph->GetGridCleanupRadiusFromGrid(Grid);
#endif

					PCGHiGenGrid::FSizeArray ParentSizes;
					PCGGraph->GetParentGridSizes(Size, ParentSizes);
					sol::table Parents = Lua.create_table();
					for (int32 p = 0; p < ParentSizes.Num(); p++) Parents[p + 1] = static_cast<int>(ParentSizes[p]);
					Entry["parent_sizes"] = Parents;

					SizeEntries[i + 1] = Entry;
				}
				Result["sizes"] = SizeEntries;

				Session.Log(FString::Printf(TEXT("[OK] list(\"grid_sizes\") -> %d grids%s"),
					Sizes.Num(), bHasUnbounded ? TEXT(" (+unbounded)") : TEXT("")));
				return Result;
#else
				Session.Log(TEXT("[FAIL] list(\"grid_sizes\") -> requires UE 5.7 or later"));
				return sol::lua_nil;
#endif
			}

			// ---- list("tracked_selection_keys") ----
			if (FType.Equals(TEXT("tracked_selection_keys"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("tracked_actor_keys"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("tracked_actors"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("list(\"tracked_selection_keys\")"));
					return sol::lua_nil;
				}
#if WITH_EDITOR && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
				FPCGSelectionKeyToSettingsMap KeyMap = PCGGraph->GetTrackedSelectionKeysToSettings();
#else
				FPCGSelectionKeyToSettingsMap KeyMap = PCGGraph->GetTrackedActorKeysToSettings();
#endif
				for (const auto& KV : KeyMap)
				{
					sol::table Entry = Lua.create_table();

					// FPCGSelectionKey summary — no ToDebugString; pick the most identifying field.
					FString KeySummary;
					if (KV.Key.ObjectPath.IsValid())
					{
						KeySummary = KV.Key.ObjectPath.ToString();
					}
					else if (KV.Key.Tag != NAME_None)
					{
						KeySummary = FString::Printf(TEXT("Tag:%s"), *KV.Key.Tag.ToString());
					}
					else if (KV.Key.SelectionClass)
					{
						KeySummary = FString::Printf(TEXT("Class:%s"), *KV.Key.SelectionClass->GetName());
					}
					else
					{
						KeySummary = FString::Printf(TEXT("Filter:%d"), static_cast<int32>(KV.Key.ActorFilter));
					}
					Entry["selection_key"] = TCHAR_TO_UTF8(*KeySummary);

					sol::table Settings = Lua.create_table();
					int32 SIdx = 1;
					// FPCGSettingsAndCulling = TPair<TSoftObjectPtr<const UPCGSettings>, bool>
					for (const FPCGSettingsAndCulling& Pair : KV.Value)
					{
						if (const UPCGSettings* S2 = Pair.Key.Get())
						{
							sol::table SEntry = Lua.create_table();
							SEntry["settings_class"] = TCHAR_TO_UTF8(*S2->GetClass()->GetName());
							SEntry["culling"] = Pair.Value;
							Settings[SIdx++] = SEntry;
						}
					}
					Entry["settings"] = Settings;
					Result[Idx++] = Entry;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"tracked_selection_keys\") -> %d"), Idx - 1));
				return Result;
#else
				Session.Log(TEXT("[FAIL] list(\"tracked_selection_keys\") -> editor-only, UE 5.7+"));
				return sol::lua_nil;
#endif
			}

			// ---- list("interop_kinds") — typed interop node availability ----
			{
				sol::object InteropResult;
				if (NSAIPCGInterops::TryList(Self, GraphInterface, FType, Params, Session, S, InteropResult))
				{
					return InteropResult;
				}
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: parameters, nodes, node_types, edges, grid_sizes, tracked_selection_keys, components, resources, interop_kinds"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// configure(type, params)
		// ================================================================
		AssetObj.set_function("configure", [GetCurrentGraph, LogMissingGraph, GraphInterface, GraphInstance, bIsInstance, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> ParamsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UPCGGraph* PCGGraph = GetCurrentGraph();

			// ---- configure("recompile") / configure("prime_cache") — zero-arg forms ----
			if (FType.Equals(TEXT("recompile"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("configure(\"recompile\")"));
					return sol::lua_nil;
				}
#if WITH_EDITOR && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				const bool bChanged = PCGGraph->Recompile();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"recompile\") -> %s"),
					bChanged ? TEXT("compiled tasks changed") : TEXT("no change")));
				return sol::make_object(Lua, bChanged);
#else
				Session.Log(TEXT("[FAIL] configure(\"recompile\") -> editor-only, UE 5.7+"));
				return sol::lua_nil;
#endif
			}
			if (FType.Equals(TEXT("prime_cache"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("prime"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("configure(\"prime_cache\")"));
					return sol::lua_nil;
				}
#if WITH_EDITOR && ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				const bool bOk = PCGGraph->PrimeGraphCompilationCache();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"prime_cache\") -> %s"), bOk ? TEXT("primed") : TEXT("no-op")));
				return sol::make_object(Lua, bOk);
#else
				Session.Log(TEXT("[FAIL] configure(\"prime_cache\") -> editor-only, UE 5.7+"));
				return sol::lua_nil;
#endif
			}

			if (!ParamsOpt.has_value())
			{
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> params table required"), *FType));
				return sol::lua_nil;
			}
			sol::table Params = ParamsOpt.value();

			// ---- configure("parameter", {name="Density", value=5.0[, override=true/false]}) ----
			if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("param"), ESearchCase::IgnoreCase))
			{
				std::string NameStr = Params.get_or<std::string>("name", "");
				if (NameStr.empty())
				{
					Session.Log(TEXT("[FAIL] configure(\"parameter\") -> 'name' required. Retry: { name='<from list(\"parameters\")>', value=<value> }."));
					return sol::lua_nil;
				}
				FName ParamName = FName(UTF8_TO_TCHAR(NameStr.c_str()));

				// Resolve the bag + desc (use GraphInterface so instances go to their override bag).
				const FInstancedPropertyBag* UserParams = GraphInterface->GetUserParametersStruct();
				const UPropertyBag* BagStruct = UserParams ? UserParams->GetPropertyBagStruct() : nullptr;
				if (!UserParams || !BagStruct || UserParams->GetNumPropertiesInBag() == 0)
				{
					Session.Log(TEXT("[FAIL] configure(\"parameter\") -> graph has no parameters. Use add(\"parameter\", {...}) first."));
					return sol::lua_nil;
				}

				const FPropertyBagPropertyDesc* Desc = UserParams->FindPropertyDescByName(ParamName);
				if (!Desc)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> parameter '%s' not found. Use list(\"parameters\") to see available."),
						*ParamName.ToString()));
					return sol::lua_nil;
				}

				// Rename branch — takes precedence; skip value/override handling when renaming.
				// Routes through UPCGGraphInterface::RenameUserParameter which emits PropertyRenamed
				// and updates any UPCGUserParameterGetSettings nodes referencing this param.
				sol::optional<std::string> RenameOpt = Params.get<sol::optional<std::string>>("rename");
				if (RenameOpt.has_value())
				{
#if WITH_EDITOR
					if (bIsInstance)
					{
						Session.Log(TEXT("[FAIL] configure(\"parameter\", rename=...) -> cannot rename on a UPCGGraphInstance; edit the base graph instead"));
						return sol::lua_nil;
					}
					const FString NewNameStr = NeoLuaStr::ToFString(RenameOpt.value());
					if (NewNameStr.IsEmpty())
					{
						Session.Log(TEXT("[FAIL] configure(\"parameter\", rename=...) -> new name must be non-empty"));
						return sol::lua_nil;
					}
					const FName NewName(*NewNameStr);
					if (UserParams->FindPropertyDescByName(NewName))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\", rename=%s) -> target name already exists. Pick another name or remove the existing parameter first."), *NewNameStr));
						return sol::lua_nil;
					}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
					const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Rename Parameter")));
					const EPropertyBagAlterationResult Result = GraphInterface->RenameUserParameter(ParamName, NewName);
					if (Result != EPropertyBagAlterationResult::Success)
					{
						const TCHAR* Why = TEXT("internal error");
						switch (Result)
						{
						case EPropertyBagAlterationResult::PropertyNameEmpty:            Why = TEXT("name is empty"); break;
						case EPropertyBagAlterationResult::PropertyNameInvalidCharacters: Why = TEXT("name has invalid characters (use SanitizePropertyName rules)"); break;
						case EPropertyBagAlterationResult::SourcePropertyNotFound:       Why = TEXT("source parameter not found"); break;
						case EPropertyBagAlterationResult::TargetPropertyNotFound:       Why = TEXT("target not found"); break;
						case EPropertyBagAlterationResult::TargetPropertyAlreadyExists:  Why = TEXT("target already exists"); break;
						default: break;
						}
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\", rename=%s) -> %s"), *NewNameStr, Why));
						return sol::lua_nil;
					}
					GraphInterface->MarkPackageDirty();
					Session.Log(FString::Printf(TEXT("[OK] configure(\"parameter\", name=\"%s\", rename=\"%s\")"),
						*ParamName.ToString(), *NewNameStr));
					return sol::make_object(Lua, true);
#else
					(void)NewName;
					Session.Log(TEXT("[FAIL] configure(\"parameter\", rename=...) requires UE 5.6+"));
					return sol::lua_nil;
#endif
#else
					Session.Log(TEXT("[FAIL] configure(\"parameter\", rename=...) -> editor-only"));
					return sol::lua_nil;
#endif
				}

				// Array ops (array_append / array_clear) — route through UpdateArrayGraphParameter
				// so child-instance propagation kicks in properly (bare SetValueSerializedString
				// on the bag doesn't walk subscribed instances the same way).
				sol::optional<sol::table> ArrayAppendOpt = Params.get<sol::optional<sol::table>>("array_append");
				sol::optional<bool> ArrayClearOpt = Params.get<sol::optional<bool>>("array_clear");
				if (ArrayAppendOpt.has_value() || ArrayClearOpt.has_value())
				{
#if !(ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
					(void)ArrayAppendOpt; (void)ArrayClearOpt;
					Session.Log(TEXT("[FAIL] configure(\"parameter\", array_append/array_clear) requires UE 5.6+"));
					return sol::lua_nil;
#else
					if (Desc->ContainerTypes.GetFirstContainerType() != EPropertyBagContainerType::Array)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\", array_append/array_clear) -> '%s' is not an Array-typed parameter (container=%d). Add it with add(\"parameter\", { ..., type={type='...', container='Array'} })."),
							*ParamName.ToString(), static_cast<int32>(Desc->ContainerTypes.GetFirstContainerType())));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Array Parameter Op")));
					GraphInterface->Modify();

					const EPropertyBagPropertyType ElemType = Desc->ValueType;
					int32 AppendedCount = 0;
					bool bCleared = false;
					sol::table AppendTable = ArrayAppendOpt.has_value() ? ArrayAppendOpt.value() : sol::table();

					const bool bUpdated = GraphInterface->UpdateArrayGraphParameter(ParamName,
						[&](FPropertyBagArrayRef& ArrRef) -> bool
					{
						bool bAnyChange = false;

						// Clear first, if requested.
						if (ArrayClearOpt.has_value() && ArrayClearOpt.value() && ArrRef.Num() > 0)
						{
							ArrRef.EmptyValues();
							bCleared = true;
							bAnyChange = true;
						}

						// Append, if requested. Dispatch per element type using the FPropertyBagArrayRef
						// typed setters. Unknown element types fall back to ImportText_Direct via the
						// inner FArrayProperty.
						if (ArrayAppendOpt.has_value())
						{
							for (auto& kv : AppendTable)
							{
								const sol::object& Val = kv.second;
								const int32 NewIdx = ArrRef.AddValue();
								EPropertyBagResult R = EPropertyBagResult::PropertyNotFound;
								switch (ElemType)
								{
								case EPropertyBagPropertyType::Bool:
									if (Val.is<bool>()) R = ArrRef.SetValueBool(NewIdx, Val.as<bool>());
									break;
								case EPropertyBagPropertyType::Byte:
									if (Val.is<int>())         R = ArrRef.SetValueByte(NewIdx, static_cast<uint8>(Val.as<int>()));
									else if (Val.is<double>()) R = ArrRef.SetValueByte(NewIdx, static_cast<uint8>(Val.as<double>()));
									break;
								case EPropertyBagPropertyType::Int32:
									if (Val.is<int>())         R = ArrRef.SetValueInt32(NewIdx, Val.as<int>());
									else if (Val.is<double>()) R = ArrRef.SetValueInt32(NewIdx, static_cast<int32>(Val.as<double>()));
									break;
								case EPropertyBagPropertyType::Int64:
									if (Val.is<int>())         R = ArrRef.SetValueInt64(NewIdx, static_cast<int64>(Val.as<int>()));
									else if (Val.is<double>()) R = ArrRef.SetValueInt64(NewIdx, static_cast<int64>(Val.as<double>()));
									break;
								case EPropertyBagPropertyType::UInt32:
									if (Val.is<int>())         R = ArrRef.SetValueUInt32(NewIdx, static_cast<uint32>(Val.as<int>()));
									else if (Val.is<double>()) R = ArrRef.SetValueUInt32(NewIdx, static_cast<uint32>(Val.as<double>()));
									break;
								case EPropertyBagPropertyType::UInt64:
									if (Val.is<int>())         R = ArrRef.SetValueUInt64(NewIdx, static_cast<uint64>(Val.as<int>()));
									else if (Val.is<double>()) R = ArrRef.SetValueUInt64(NewIdx, static_cast<uint64>(Val.as<double>()));
									break;
								case EPropertyBagPropertyType::Float:
									if (Val.is<double>())      R = ArrRef.SetValueFloat(NewIdx, static_cast<float>(Val.as<double>()));
									else if (Val.is<int>())    R = ArrRef.SetValueFloat(NewIdx, static_cast<float>(Val.as<int>()));
									break;
								case EPropertyBagPropertyType::Double:
									if (Val.is<double>())      R = ArrRef.SetValueDouble(NewIdx, Val.as<double>());
									else if (Val.is<int>())    R = ArrRef.SetValueDouble(NewIdx, static_cast<double>(Val.as<int>()));
									break;
								case EPropertyBagPropertyType::Name:
									if (Val.is<std::string>()) R = ArrRef.SetValueName(NewIdx, FName(UTF8_TO_TCHAR(Val.as<std::string>().c_str())));
									break;
								case EPropertyBagPropertyType::String:
									if (Val.is<std::string>()) R = ArrRef.SetValueString(NewIdx, NeoLuaStr::ToFString(Val.as<std::string>()));
									break;
								case EPropertyBagPropertyType::SoftObject:
								case EPropertyBagPropertyType::SoftClass:
									if (Val.is<std::string>()) R = ArrRef.SetValueSoftPath(NewIdx, FSoftObjectPath(NeoLuaStr::ToFString(Val.as<std::string>())));
									break;
								case EPropertyBagPropertyType::Object:
									if (Val.is<std::string>())
									{
										FString Path = NeoLuaStr::ToFString(Val.as<std::string>());
										if (UObject* Obj = NeoLuaAsset::Resolve<UObject>(Path))
										{
											R = ArrRef.SetValueObject(NewIdx, Obj);
										}
									}
									break;
								default:
									// Unknown — rollback the slot we added.
									ArrRef.RemoveValues(NewIdx, 1);
									Session.Log(FString::Printf(TEXT("[WARN] configure(\"parameter\", array_append) -> unsupported element type '%s' for '%s'"),
										UTF8_TO_TCHAR(PropertyBagTypeToString(ElemType)), *ParamName.ToString()));
									continue;
								}

								if (R == EPropertyBagResult::Success)
								{
									AppendedCount++;
									bAnyChange = true;
								}
								else
								{
									// Type-mismatch or other failure — rollback the slot we added.
									ArrRef.RemoveValues(NewIdx, 1);
									Session.Log(FString::Printf(TEXT("[WARN] configure(\"parameter\", array_append) -> could not set element for '%s' (type mismatch?)"),
										*ParamName.ToString()));
								}
							}
						}

						return bAnyChange;
					});

					if (!bUpdated)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\", array_*) -> UpdateArrayGraphParameter returned false for '%s'. Verify the parameter is an Array and exists."),
							*ParamName.ToString()));
						return sol::lua_nil;
					}

					GraphInterface->MarkPackageDirty();
					Session.Log(FString::Printf(TEXT("[OK] configure(\"parameter\", name=\"%s\")%s%s"),
						*ParamName.ToString(),
						bCleared ? TEXT(" cleared") : TEXT(""),
						AppendedCount > 0 ? *FString::Printf(TEXT(" appended=%d"), AppendedCount) : TEXT("")));
					return sol::make_object(Lua, true);
#endif // ENGINE_MINOR_VERSION >= 6
				}

				// Handle explicit override flag (instance-only) — validate combos BEFORE any mutation.
				sol::optional<bool> OverrideOpt = Params.get<sol::optional<bool>>("override");
				if (OverrideOpt.has_value() && !bIsInstance)
				{
					Session.Log(TEXT("[WARN] configure(\"parameter\", override=...) is only valid on UPCGGraphInstance — ignoring"));
					OverrideOpt = sol::nullopt;
				}

				// Value write (optional — caller may only want to flip override).
				sol::object ValueObj = Params["value"];
				const bool bHasValue = ValueObj.valid() && !ValueObj.is<sol::lua_nil_t>();

				// Reject override=false + value=X: the engine's RefreshParameters will auto-re-override
				// on ValueModifiedLocally if the value differs from the parent's (PCGGraph.cpp:2879-2901),
				// so the 'override=false' would be silently reverted. Force the user to pick one intent.
				if (OverrideOpt.has_value() && !OverrideOpt.value() && bHasValue)
				{
					Session.Log(TEXT("[FAIL] configure(\"parameter\") -> cannot combine 'override=false' with 'value=...'. "
						"A value write auto-overrides the parameter. Use { override=false } alone to reset to parent, "
						"or { value=... } (with optional override=true) to write a specific override value."));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Set Parameter")));
				GraphInterface->Modify();

				// override=false → ResetPropertyToDefault (clears override, resets to parent value).
				if (OverrideOpt.has_value() && !OverrideOpt.value() && GraphInstance && Desc->CachedProperty)
				{
					GraphInstance->ResetPropertyToDefault(Desc->CachedProperty);
				}

				if (bHasValue)
				{
					FString BagErr;
					const bool bWrote = PCGApplyValueThroughPublicAPI(GraphInterface, *Desc, ValueObj, BagErr);
					if (!bWrote)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> could not set '%s' (%s). Expected type '%s'. Use list(\"parameters\") to inspect."),
							*ParamName.ToString(), *BagErr, UTF8_TO_TCHAR(PropertyBagTypeToString(Desc->ValueType))));
						return sol::lua_nil;
					}
				}

				// override=true is usually redundant after a ValueModifiedLocally (auto-override kicks in),
				// but keep it as an explicit no-op bridge for callers that only flip the bit without a value.
				if (OverrideOpt.has_value() && OverrideOpt.value() && GraphInstance && Desc->CachedProperty)
				{
					GraphInstance->UpdatePropertyOverride(Desc->CachedProperty, true);
				}

				GraphInterface->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"parameter\", name=\"%s\")%s%s"),
					*ParamName.ToString(),
					bHasValue ? TEXT(" value=set") : TEXT(""),
					OverrideOpt.has_value() ? (OverrideOpt.value() ? TEXT(" override=true") : TEXT(" override=false")) : TEXT("")));
				return sol::make_object(Lua, true);
			}

			// ---- configure("instance", {graph=..., copy_overrides_from=...}) ----
			if (FType.Equals(TEXT("instance"), ESearchCase::IgnoreCase))
			{
				if (!bIsInstance || !GraphInstance)
				{
					Session.Log(TEXT("[FAIL] configure(\"instance\") -> only valid on UPCGGraphInstance assets"));
					return sol::lua_nil;
				}
				int32 SetCount = 0;
				sol::optional<std::string> NewGraphOpt = Params.get<sol::optional<std::string>>("graph");
				if (NewGraphOpt.has_value())
				{
					FString Path = NeoLuaStr::ToFString(NewGraphOpt.value());
					UPCGGraphInterface* NewBase = NeoLuaAsset::Resolve<UPCGGraphInterface>(Path);
					if (!NewBase)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"instance\", graph=%s) -> graph not found"), *Path));
						return sol::lua_nil;
					}
					if (!GraphInstance->CanGraphInterfaceBeSet(NewBase))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"instance\", graph=%s) -> would create recursion"), *Path));
						return sol::lua_nil;
					}
					const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Set Instance Graph")));
					GraphInstance->Modify();
					GraphInstance->SetGraph(NewBase);
					SetCount++;
				}
				sol::optional<std::string> CopyFromOpt = Params.get<sol::optional<std::string>>("copy_overrides_from");
				if (CopyFromOpt.has_value())
				{
					FString Path = NeoLuaStr::ToFString(CopyFromOpt.value());
					UPCGGraphInterface* Src = NeoLuaAsset::Resolve<UPCGGraphInterface>(Path);
					if (!Src)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"instance\", copy_overrides_from=%s) -> source not found"), *Path));
						return sol::lua_nil;
					}
					// Engine's CopyParameterOverrides (PCGGraph.cpp:2690-2710) silently early-returns when
					// the source and destination do not share the same base UPCGGraph. Pre-check so a
					// mismatched copy surfaces as a failure instead of a fake "1 change" log.
					if (GraphInstance->GetGraph() != Src->GetGraph())
					{
						const UPCGGraph* DstBase = GraphInstance->GetGraph();
						const UPCGGraph* SrcBase = Src->GetGraph();
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"instance\", copy_overrides_from=%s) -> source and destination must share the same base graph. Destination base: %s. Source base: %s."),
							*Path,
							DstBase ? *DstBase->GetPathName() : TEXT("<null>"),
							SrcBase ? *SrcBase->GetPathName() : TEXT("<null>")));
						return sol::lua_nil;
					}
					const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Copy Instance Overrides")));
					GraphInstance->Modify();
					GraphInstance->CopyParameterOverrides(Src);
					SetCount++;
				}
				GraphInstance->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] configure(\"instance\") -> %d change(s)"), SetCount));
				return sol::make_object(Lua, true);
			}

			// ---- configure("node", {index=N, ...}) or configure("node", {name="...", ...}) ----
			if (FType.Equals(TEXT("node"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("configure(\"node\")"));
					return sol::lua_nil;
				}
				const TArray<UPCGNode*>& Nodes = PCGGraph->GetNodes();
				UPCGNode* TargetNode = nullptr;
				int32 FoundIndex = -1;

				// Find by index
				sol::optional<int> NodeIdx = Params.get<sol::optional<int>>("index");
				if (NodeIdx.has_value())
				{
					int32 Idx = NodeIdx.value();
					if (Idx >= 0 && Idx < Nodes.Num())
					{
						TargetNode = Nodes[Idx];
						FoundIndex = Idx;
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"node\") -> index %d out of range (valid 0..%d, %d nodes). Use list(\"nodes\") for valid indexes."),
							Idx, Nodes.Num() - 1, Nodes.Num()));
						return sol::lua_nil;
					}
				}
				else
				{
					// Find by name/title
					std::string NameStr = Params.get_or<std::string>("name", "");
					if (NameStr.empty())
					{
						Session.Log(TEXT("[FAIL] configure(\"node\") -> 'index' or 'name' required. Retry with { index=<int>, ... } or { name='<title from list(\"nodes\")>', ... }."));
						return sol::lua_nil;
					}

					FString SearchName = NeoLuaStr::ToFString(NameStr);
					for (int32 i = 0; i < Nodes.Num(); i++)
					{
						if (!Nodes[i]) continue;
						FString Title = Nodes[i]->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
						if (Title.Contains(SearchName, ESearchCase::IgnoreCase))
						{
							TargetNode = Nodes[i];
							FoundIndex = i;
							break;
						}
					}

					if (!TargetNode)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"node\") -> no node matching '%s'. Use list(\"nodes\") to see available titles."), *SearchName));
						return sol::lua_nil;
					}
				}

				FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Configure Node")));
				PCGGraph->Modify();
				TargetNode->Modify();

				// Keys handled specially at the node level (not on settings)
				const TSet<FString> ReservedKeys = { TEXT("index"), TEXT("name"), TEXT("title"), TEXT("x"), TEXT("y"), TEXT("enabled"), TEXT("debug"), TEXT("comment"), TEXT("mesh"), TEXT("meshes"), TEXT("weight"), TEXT("append") };
				int32 SetCount = 0;

				// --- Handle node-level special keys ---

#if WITH_EDITOR
				// Title
				sol::optional<std::string> TitleOpt = Params.get<sol::optional<std::string>>("title");
				if (TitleOpt.has_value())
				{
					FName NewTitle = FName(UTF8_TO_TCHAR(TitleOpt.value().c_str()));
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
					TargetNode->SetNodeTitle(NewTitle);
#else
					TargetNode->NodeTitle = NewTitle;
#endif
					SetCount++;
				}

				// Position
				sol::optional<int> XOpt = Params.get<sol::optional<int>>("x");
				sol::optional<int> YOpt = Params.get<sol::optional<int>>("y");
				if (XOpt.has_value() || YOpt.has_value())
				{
					int32 CurX = 0, CurY = 0;
					TargetNode->GetNodePosition(CurX, CurY);
					TargetNode->SetNodePosition(XOpt.value_or(CurX), YOpt.value_or(CurY));
					SetCount++;
				}
#endif

#if WITH_EDITORONLY_DATA
				// Comment
				sol::optional<std::string> CommentOpt = Params.get<sol::optional<std::string>>("comment");
				if (CommentOpt.has_value())
				{
					TargetNode->NodeComment = NeoLuaStr::ToFStringOpt(CommentOpt);
					SetCount++;
				}
#endif

				// Enabled / Debug (on settings)
				UPCGSettings* Settings = TargetNode->GetSettings();

				// Static Mesh Spawner meshes: mesh="/Game/..", weight=, or meshes={...}, append=
				{
					FString MeshError;
					if (!ApplySpawnerMeshes(Settings, Params, SetCount, MeshError))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"node\", index=%d) -> %s"), FoundIndex, *MeshError));
						return sol::lua_nil;
					}
				}
				sol::optional<bool> EnabledOpt = Params.get<sol::optional<bool>>("enabled");
				if (EnabledOpt.has_value() && Settings)
				{
					Settings->Modify();
					Settings->SetEnabled(EnabledOpt.value());
					SetCount++;
				}

				sol::optional<bool> DebugOpt = Params.get<sol::optional<bool>>("debug");
				if (DebugOpt.has_value() && Settings)
				{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					Settings->SetDebugged(DebugOpt.value());
#else
					Settings->Modify();
					Settings->bDebug = DebugOpt.value();
#endif
					SetCount++;
				}

				// --- Handle settings properties via reflection ---
				if (Settings)
				{
					bool bSettingsModified = false;
					for (auto& kv : Params)
					{
						if (!kv.first.is<std::string>()) continue;
						FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());
						if (ReservedKeys.Contains(Key)) continue;

						FString ValueStr;
						if (kv.second.is<std::string>())
							ValueStr = NeoLuaStr::ToFString(kv.second.as<std::string>());
						else if (kv.second.is<double>())
							ValueStr = FString::SanitizeFloat(kv.second.as<double>());
						else if (kv.second.is<int>())
							ValueStr = FString::FromInt(kv.second.as<int>());
						else if (kv.second.is<bool>())
							ValueStr = kv.second.as<bool>() ? TEXT("true") : TEXT("false");
						else
							continue;

						if (!bSettingsModified)
						{
							Settings->Modify();
							bSettingsModified = true;
						}

						if (SetPropertyByReflection(Settings, Key, ValueStr))
						{
							SetCount++;
						}
						else
						{
							Session.Log(FString::Printf(TEXT("[WARN] configure(\"node\") -> property '%s' not found or value format invalid. Use list(\"nodes\")[%d].properties to inspect reflected settings."),
								*Key, FoundIndex));
						}
					}
				}

				if (SetCount == 0)
				{
					// Do not Cancel() here: UTransBuffer::Cancel cannot cancel a nested transaction
					// partially and instead cancels the enclosing execute_script transaction, which
					// breaks Lua transaction isolation for every later operation in the script.
					// Modify() without a property change leaves an inert snapshot, so failing is safe.
					Session.Log(FString::Printf(
						TEXT("[FAIL] configure(\"node\", index=%d) -> no properties were set. Use list(\"nodes\")[%d].properties to inspect reflected settings."),
						FoundIndex,
						FoundIndex));
					return sol::lua_nil;
				}

#if WITH_EDITOR
				PCGGraph->ForceNotificationForEditor(EPCGChangeType::Settings);
#endif
				PCGGraph->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] configure(\"node\", index=%d) -> %d properties set"), FoundIndex, SetCount));
				return sol::make_object(Lua, true);
			}

			// ---- configure("graph", {seed=42, use_hierarchical_generation=true, ...}) ----
			if (FType.Equals(TEXT("graph"), ESearchCase::IgnoreCase))
			{
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("configure(\"graph\")"));
					return sol::lua_nil;
				}
				FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Configure Graph")));
				PCGGraph->Modify();

				int32 SetCount = 0;

				for (auto& kv : Params)
				{
					if (!kv.first.is<std::string>()) continue;
					FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());

					FString ValueStr;
					if (kv.second.is<std::string>())
						ValueStr = NeoLuaStr::ToFString(kv.second.as<std::string>());
					else if (kv.second.is<double>())
						ValueStr = FString::SanitizeFloat(kv.second.as<double>());
					else if (kv.second.is<int>())
						ValueStr = FString::FromInt(kv.second.as<int>());
					else if (kv.second.is<bool>())
						ValueStr = kv.second.as<bool>() ? TEXT("true") : TEXT("false");
					else
						continue;

					if (SetPropertyByReflection(PCGGraph, Key, ValueStr))
					{
						SetCount++;
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] configure(\"graph\") -> property '%s' not found"), *Key));
					}
				}

				if (SetCount == 0)
				{
					// See configure("node"): a nested Cancel() would cancel the whole Lua transaction.
					Session.Log(TEXT("[FAIL] configure(\"graph\") -> no properties were set. Use list_properties() to inspect writable graph fields."));
					return sol::lua_nil;
				}

#if WITH_EDITOR
				PCGGraph->ForceNotificationForEditor(EPCGChangeType::Structural);
#endif
				PCGGraph->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] configure(\"graph\") -> %d properties set"), SetCount));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> unknown type. Valid: parameter, node, graph, instance, recompile, prime_cache"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// add("parameter", {name="Density", type="Float", value=1.0})
		// add("parameter", {name="Mesh", type={type="SoftObject", class="StaticMesh"}})
		// add("parameter", {name="Mode", type={type="Enum", enum="/Script/PCG.EPCGHiGenGrid"}, value="Grid256"})
		// ================================================================
		AssetObj.set_function("add", [GetCurrentGraph, LogMissingGraph, GraphInterface, bIsInstance, &Session](sol::table Self,
			const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UPCGGraph* PCGGraph = GetCurrentGraph();

			// ---- add("node", {type=...}) / add("terrain_writeback", {...}) — typed interop helpers ----
			{
				sol::object InteropResult;
				if (NSAIPCGInterops::TryAdd(Self, GraphInterface, FType, Params, Session, S, InteropResult))
				{
					return InteropResult;
				}
			}

			if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("param"), ESearchCase::IgnoreCase))
			{
				if (bIsInstance)
				{
					Session.Log(TEXT("[FAIL] add(\"parameter\") -> cannot add parameters on a UPCGGraphInstance; edit the base graph instead"));
					return sol::lua_nil;
				}
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("add(\"parameter\")"));
					return sol::lua_nil;
				}
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"parameter\") -> {name=.., type=.., value=..} required. Supported types: Bool, Byte, Int32, Int64, UInt32, UInt64, Float, Double, Name, String, SoftObject, or table form {type='Enum'|'Struct'|'Object'|'SoftObject'|'Class'|'SoftClass', enum=/struct=/class=<ref>}."));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				std::string NameStr = P.get_or<std::string>("name", "");
				if (NameStr.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"parameter\") -> 'name' required"));
					return sol::lua_nil;
				}
				FName ParamName = FName(UTF8_TO_TCHAR(NameStr.c_str()));

				// Check for duplicates first (clearer than a PropertyNameAlreadyExists error).
				if (const FInstancedPropertyBag* Existing = PCGGraph->GetUserParametersStruct())
				{
					if (Existing->FindPropertyDescByName(ParamName))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\") -> '%s' already exists. Use configure(\"parameter\", ...) to update, or remove(\"parameter\", {name=\"%s\"}) first."),
							*ParamName.ToString(), *ParamName.ToString()));
						return sol::lua_nil;
					}
				}

				sol::object TypeSpec = P["type"];
				if (!TypeSpec.valid() || TypeSpec.is<sol::lua_nil_t>())
				{
					Session.Log(TEXT("[FAIL] add(\"parameter\") -> 'type' required (e.g. type='Float' or type={type='SoftObject', class='StaticMesh'})"));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Add Parameter")));
				PCGGraph->Modify();

				FString AddErr;
				FPropertyBagPropertyDesc NewDesc;
				if (!NeoLuaProperty::MakePropertyBagPropertyDesc(ParamName, TypeSpec, NewDesc, AddErr))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\", name=\"%s\") -> %s"), *ParamName.ToString(), *AddErr));
					return sol::lua_nil;
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				const EPropertyBagAlterationResult AddResult = PCGGraph->AddUserParameters({ NewDesc });
				if (AddResult != EPropertyBagAlterationResult::Success)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\", name=\"%s\") -> %s"),
						*ParamName.ToString(), *PCGPropertyBagAlterationResultToString(AddResult)));
					return sol::lua_nil;
				}
#else
				PCGGraph->AddUserParameters({ NewDesc });
#endif

				// Set initial value if provided (TypeSpec-aware, handles struct tables too).
				sol::object ValueObj = P["value"];
				if (ValueObj.valid() && !ValueObj.is<sol::lua_nil_t>())
				{
					FString SetErr;
					if (!PCGApplyValueThroughPublicAPI(PCGGraph, NewDesc, ValueObj, SetErr))
					{
						Session.Log(FString::Printf(TEXT("[WARN] add(\"parameter\", name=\"%s\") -> property added but value not set: %s"),
							*ParamName.ToString(), *SetErr));
					}
				}

				PCGGraph->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] add(\"parameter\", name=\"%s\")"), *ParamName.ToString()));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: parameter, node (typed interop kinds), terrain_writeback"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// remove("parameter", {name="Density"})
		// ================================================================
		AssetObj.set_function("remove", [GetCurrentGraph, LogMissingGraph, bIsInstance, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);
			UPCGGraph* PCGGraph = GetCurrentGraph();

			if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("param"), ESearchCase::IgnoreCase))
			{
				if (bIsInstance)
				{
					Session.Log(TEXT("[FAIL] remove(\"parameter\") -> cannot remove parameters on a UPCGGraphInstance; edit the base graph instead"));
					return sol::lua_nil;
				}
				if (!PCGGraph)
				{
					LogMissingGraph(TEXT("remove(\"parameter\")"));
					return sol::lua_nil;
				}

				FName ParamName;
				if (Id.is<sol::table>())
				{
					sol::table P = Id.as<sol::table>();
					std::string NameStr = P.get_or<std::string>("name", "");
					if (NameStr.empty())
					{
						Session.Log(TEXT("[FAIL] remove(\"parameter\") -> {name=..} required"));
						return sol::lua_nil;
					}
					ParamName = FName(UTF8_TO_TCHAR(NameStr.c_str()));
				}
				else if (Id.is<std::string>())
				{
					ParamName = FName(UTF8_TO_TCHAR(Id.as<std::string>().c_str()));
				}
				else
				{
					Session.Log(TEXT("[FAIL] remove(\"parameter\") -> {name=..} or name string required"));
					return sol::lua_nil;
				}

				// Verify the parameter exists before removing
				const FInstancedPropertyBag* UserParams = PCGGraph->GetUserParametersStruct();
				const UPropertyBag* BagStruct = UserParams ? UserParams->GetPropertyBagStruct() : nullptr;
				const FPropertyBagPropertyDesc* TargetDesc = UserParams ? UserParams->FindPropertyDescByName(ParamName) : nullptr;

				if (!UserParams || !BagStruct || UserParams->GetNumPropertiesInBag() == 0)
				{
					Session.Log(TEXT("[FAIL] remove(\"parameter\") -> graph has no parameters"));
					return sol::lua_nil;
				}
				if (!TargetDesc)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"parameter\") -> '%s' not found. Use list(\"parameters\") to see available."), *ParamName.ToString()));
					return sol::lua_nil;
				}

				const FGuid TargetGuid = TargetDesc->ID;

				// Is the parameter currently referenced by a UPCGUserParameterGetSettings node?
				// Determines whether we emit RemovedUsed (so OnGraphParametersChanged strips the
				// orphaned getter nodes from the graph) or RemovedUnused. Falling back to
				// GraphPostLoad (as UpdateUserParametersStruct did) is wrong — the cleanup loop
				// at PCGGraph.cpp:2110-2115 only fires for RemovedUsed | RemovedUnused |
				// PropertyRenamed | PropertyTypeModified.
				bool bWasUsed = false;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				for (const UPCGNode* Node : PCGGraph->GetNodes())
				{
					if (!Node) continue;
					if (const UPCGUserParameterGetSettings* Getter = Cast<UPCGUserParameterGetSettings>(Node->GetSettings()))
					{
						if (Getter->PropertyGuid == TargetGuid)
						{
							bWasUsed = true;
							break;
						}
					}
				}
#endif

				const FScopedTransaction Transaction(FText::FromString(TEXT("PCG: Remove Parameter")));
				PCGGraph->Modify();

				bool bRemoved = false;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				PCGGraph->UpdateUserParametersStruct([&](FInstancedPropertyBag& UserParameters)
				{
					bRemoved = UserParameters.RemovePropertyByName(ParamName) == EPropertyBagAlterationResult::Success;
				});
#else
				PCGGraph->UpdateUserParametersStruct([&](FInstancedPropertyBag& UserParameters)
				{
					UserParameters.RemovePropertyByName(ParamName);
					bRemoved = true;
				});
#endif
				if (!bRemoved)
				{
					Session.Log(TEXT("[FAIL] remove(\"parameter\") -> could not remove parameter"));
					return sol::lua_nil;
				}

				PCGGraph->OnGraphParametersChanged(
					bWasUsed ? EPCGGraphParameterEvent::RemovedUsed : EPCGGraphParameterEvent::RemovedUnused,
					ParamName);

				PCGGraph->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] remove(\"parameter\", name=\"%s\") -> %s"),
					*ParamName.ToString(), bWasUsed ? TEXT("used; getter nodes cleaned up") : TEXT("unused")));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: parameter"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// generate() — trigger generation on all level components using this graph
		// ================================================================
		// Shared body of generate() and generate_report(): matches components, runs the pre-check
		// and triggers UPCGComponent::Generate on the ones the engine would not silently skip.
		struct FGenerateRun
		{
			bool bOk = false;
			int32 Triggered = 0;
			int32 Total = 0;
			TArray<FPCGGenerateSkip> Skipped;
			TArray<TPair<FString, FString>> TriggeredComponents;
			FString Error;
		};
		auto RunGenerate = [GetCurrentGraph, LogMissingGraph, GraphInstance, bIsInstance, &Session](const TCHAR* Verb, bool bForce, bool bRequireBounds, bool bDryRun) -> FGenerateRun
		{
			FGenerateRun Run;
			UPCGGraph* PCGGraph = GetCurrentGraph();
			if (!PCGGraph)
			{
				LogMissingGraph(Verb);
				Run.Error = TEXT("no base graph");
				return Run;
			}
			if (!GEditor)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> no editor available"), Verb));
				Run.Error = TEXT("no editor");
				return Run;
			}
			UWorld* World = GEditor->GetEditorWorldContext().World();
			if (!World)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] %s -> no editor world"), Verb));
				Run.Error = TEXT("no editor world");
				return Run;
			}

			// When the opened asset is a UPCGGraphInstance, scope generation to components
			// that reference THIS specific instance. Otherwise, match any component whose
			// underlying graph matches (covers components using a bare UPCGGraph or a
			// different instance wrapping the same graph).
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				AActor* Actor = *It;
				if (!Actor) continue;

				TArray<UPCGComponent*> PCGComponents;
				Actor->GetComponents<UPCGComponent>(PCGComponents);

				for (UPCGComponent* Comp : PCGComponents)
				{
					if (!Comp) continue;

					const bool bMatches = bIsInstance
						? (Comp->GetGraphInstance() == GraphInstance)
						: (Comp->GetGraph() == PCGGraph);
					if (!bMatches) continue;

					++Run.Total;
					FPCGGenerateSkip Skip;
					if (!CheckComponentBeforeGenerate(Comp, Actor, bRequireBounds, Skip))
					{
						// The engine skips these silently (no error, no generation); report a structured reason instead.
						Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s/%s skipped: reason=%s (%s)"),
							Verb, *Skip.ActorLabel, *Skip.Component, *Skip.Reason, *Skip.Hint));
						Run.Skipped.Add(MoveTemp(Skip));
						continue;
					}
					if (!Skip.bBoundsValid)
					{
						// require_bounds=false: warn and trigger anyway.
						Session.Log(FString::Printf(TEXT("[WARN] %s -> component '%s' on actor '%s' has no bounds (no primitive component or volume); PCG will skip it. Add a mesh/volume to the actor or use a PCGVolume."),
							Verb, *Comp->GetName(), *Actor->GetActorLabel()));
					}
					if (!bDryRun)
					{
						Comp->Generate(bForce);
					}
					Run.TriggeredComponents.Add(TPair<FString, FString>(Actor->GetActorLabel(), Comp->GetName()));
					++Run.Triggered;
				}
			}

			Run.bOk = true;
			if (Run.Triggered > 0)
			{
				Session.Log(FString::Printf(TEXT("[OK] %s(force=%s)%s%s -> triggered on %d of %d components (%d skipped)"),
					Verb,
					bForce ? TEXT("true") : TEXT("false"),
					bIsInstance ? TEXT(" [instance-scoped]") : TEXT(""),
					bDryRun ? TEXT(" [dry-run]") : TEXT(""),
					Run.Triggered, Run.Total, Run.Skipped.Num()));
			}
			else if (Run.Total > 0)
			{
				Session.Log(FString::Printf(TEXT("[OK] %s -> %d matching component(s), none triggered (%d skipped with reasons above)"), Verb, Run.Total, Run.Skipped.Num()));
			}
			else
			{
				Session.Log(FString::Printf(TEXT("[OK] %s -> no level components found using this %s. Place a PCG component first."),
					Verb, bIsInstance ? TEXT("instance") : TEXT("graph")));
			}
			return Run;
		};
		auto ReadGenerateOpts = [](sol::optional<sol::table> OptsOpt, bool& bOutRequireBounds, bool& bOutDryRun)
		{
			bOutRequireBounds = true;
			bOutDryRun = false;
			if (OptsOpt.has_value())
			{
				bOutRequireBounds = OptsOpt.value().get_or("require_bounds", true);
				bOutDryRun = OptsOpt.value().get_or("dry_run", false);
			}
		};

		AssetObj.set_function("generate", [RunGenerate, ReadGenerateOpts](sol::table /*self*/,
			sol::optional<bool> ForceOpt, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			bool bRequireBounds = true, bDryRun = false;
			ReadGenerateOpts(OptsOpt, bRequireBounds, bDryRun);
			const FGenerateRun Run = RunGenerate(TEXT("generate()"), ForceOpt.value_or(true), bRequireBounds, bDryRun);
			if (!Run.bOk)
			{
				return sol::lua_nil;
			}
			// The return stays a count; generate_report() carries the reasons.
			return sol::make_object(Lua, Run.Triggered);
		});

		AssetObj.set_function("generate_report", [RunGenerate, ReadGenerateOpts](sol::table /*self*/,
			sol::optional<bool> ForceOpt, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			bool bRequireBounds = true, bDryRun = false;
			ReadGenerateOpts(OptsOpt, bRequireBounds, bDryRun);
			const FGenerateRun Run = RunGenerate(TEXT("generate_report()"), ForceOpt.value_or(true), bRequireBounds, bDryRun);
			sol::table Result = Lua.create_table();
			Result["ok"] = Run.bOk;
			if (!Run.Error.IsEmpty())
			{
				Result["error"] = TCHAR_TO_UTF8(*Run.Error);
			}
			Result["triggered"] = Run.Triggered;
			Result["total"] = Run.Total;
			Result["dry_run"] = bDryRun;
			Result["require_bounds"] = bRequireBounds;
			sol::table Skipped = Lua.create_table();
			int32 Index = 1;
			for (const FPCGGenerateSkip& Skip : Run.Skipped)
			{
				sol::table E = Lua.create_table();
				E["actor_label"] = TCHAR_TO_UTF8(*Skip.ActorLabel);
				E["actor_path"] = TCHAR_TO_UTF8(*Skip.ActorPath);
				E["component"] = TCHAR_TO_UTF8(*Skip.Component);
				E["reason"] = TCHAR_TO_UTF8(*Skip.Reason);
				E["hint"] = TCHAR_TO_UTF8(*Skip.Hint);
				sol::table Bounds = Lua.create_table();
				Bounds["valid"] = Skip.bBoundsValid;
				E["bounds"] = Bounds;
				Skipped[Index++] = E;
			}
			Result["skipped"] = Skipped;
			sol::table Triggered = Lua.create_table();
			Index = 1;
			for (const TPair<FString, FString>& Pair : Run.TriggeredComponents)
			{
				sol::table E = Lua.create_table();
				E["actor_label"] = TCHAR_TO_UTF8(*Pair.Key);
				E["component"] = TCHAR_TO_UTF8(*Pair.Value);
				Triggered[Index++] = E;
			}
			Result["triggered_components"] = Triggered;
			return Result;
		});

		// ---- generate_standalone(opts?) — UE 5.8+ Asset/Level-usage graphs, no component ----
		AssetObj.set_function("generate_standalone", [GraphInterface, &Session](sol::table /*self*/,
			sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
#if NSAI_PCG_STANDALONE_GENERATION
			int32 Seed = 42;
			if (OptsOpt.has_value())
			{
				sol::object SeedObj = OptsOpt.value()["seed"];
				if (SeedObj.is<double>())
				{
					Seed = static_cast<int32>(SeedObj.as<double>());
				}
				else if (SeedObj.valid() && !SeedObj.is<sol::lua_nil_t>())
				{
					Session.Log(TEXT("[FAIL] generate_standalone() -> 'seed' must be a number"));
					return sol::lua_nil;
				}
			}
			FString Error;
			const int32 JobId = NSAIPCGStandalone::Start(GraphInterface, Seed, Error);
			if (JobId <= 0)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] generate_standalone() -> %s"), *Error));
				return sol::lua_nil;
			}
			NSAIPCGStandalone::FJobSnapshot Job;
			NSAIPCGStandalone::GetSnapshot(JobId, Job);
			Session.Log(FString::Printf(TEXT("[OK] generate_standalone(seed=%d) -> job %d (%s usage, %s)"),
				Seed, JobId, *Job.Usage, *Job.Status));
			return StandaloneJobToTable(Lua, Job);
#else
			Session.Log(TEXT("[FAIL] generate_standalone() -> standalone graph generation requires UE 5.8+ (PCG execution sources)"));
			return sol::lua_nil;
#endif
		});
	});
}

namespace NSAIPCGExtension
{
	const TArray<FLuaFunctionDoc>& GetPCGLuaDocs()
	{
		return PCGDocs;
	}

	void BindPCGLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindPCG(Lua, Session);
	}

	void BindAllPCGLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindPCG(Lua, Session);
		NSAIPCGInterops::BindLua(Lua, Session);
	}
}


#endif
