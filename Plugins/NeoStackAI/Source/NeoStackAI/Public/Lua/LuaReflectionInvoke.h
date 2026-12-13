// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Header-only helpers for calling engine UFUNCTIONs by reflection when the
// declaring header is private, Internal or NoRedist.
//
//   FString Error;
//   UClass* Library = NeoLuaReflection::ResolveClassByPath(
//       TEXT("/Script/DynamicWindEditor.DynamicWindBlueprintLibrary"),
//       TEXT("DynamicWindEditor"), TEXT("DynamicWind"), Error);
//   const NeoLuaReflection::FParamSpec Expected[] = {
//       { TEXT("TreeStaticMesh"), FObjectPropertyBase::StaticClass() },
//       { TEXT("ReturnValue"), FBoolProperty::StaticClass() } };
//   UFunction* Fn = NeoLuaReflection::FindStaticFunctionChecked(
//       Library, TEXT("ConvertPivotPainterTreeToSkeletalMesh"), Expected, TEXT("DynamicWind"), Error);
//   NeoLuaReflection::FInvocation Call(Library->GetDefaultObject(), Fn);
//   Call.SetObject(TEXT("TreeStaticMesh"), Mesh, Error) && Call.SetInt(TEXT("TreePivotUVIndex"), 1, Error);
//   Call.Invoke();
//   bool bResult = false; Call.GetBool(NeoLuaReflection::ReturnValueName(), bResult, Error);
//
// Every failure produces a "<Contract> reflection contract changed: ..." error
// so callers can surface it as a structured error instead of a crash.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace NeoLuaReflection
{
	inline FName ReturnValueName()
	{
		return FName(TEXT("ReturnValue"));
	}

	inline FString ContractChangedError(const TCHAR* Contract, const FString& Detail)
	{
		return FString::Printf(TEXT("%s reflection contract changed: %s"), Contract ? Contract : TEXT("Engine"), *Detail);
	}

	// Resolve a UClass by its /Script/<Module>.<Class> path. When the class is
	// not yet registered and a module name is given, the module is loaded by
	// name (no link-time dependency) and the lookup retried.
	inline UClass* ResolveClassByPath(const FString& ClassPath, const TCHAR* ModuleToLoad, const TCHAR* Contract, FString& OutError)
	{
		UClass* Class = FindObject<UClass>(nullptr, *ClassPath);
		if (!Class && ModuleToLoad && *ModuleToLoad)
		{
			FModuleManager& Modules = FModuleManager::Get();
			if (Modules.ModuleExists(ModuleToLoad) && !Modules.IsModuleLoaded(ModuleToLoad))
			{
				Modules.LoadModule(ModuleToLoad);
			}
			Class = FindObject<UClass>(nullptr, *ClassPath);
			if (!Class)
			{
				Class = LoadObject<UClass>(nullptr, *ClassPath);
			}
		}
		if (!Class)
		{
			OutError = FString::Printf(
				TEXT("%s is unavailable: class %s did not resolve (enable the plugin that provides it and restart the editor)."),
				Contract ? Contract : TEXT("Engine"), *ClassPath);
		}
		return Class;
	}

	// One expected parameter of a reflected function. Type == nullptr accepts
	// any property class; otherwise the property must be of (or derive from)
	// that FField class, e.g. FObjectPropertyBase::StaticClass().
	struct FParamSpec
	{
		FName Name;
		FFieldClass* Type = nullptr;
	};

	inline bool CheckFunctionParams(UFunction* Function, TConstArrayView<FParamSpec> Expected, const TCHAR* Contract, FString& OutError)
	{
		if (!Function)
		{
			OutError = ContractChangedError(Contract, TEXT("function is null"));
			return false;
		}
		for (const FParamSpec& Spec : Expected)
		{
			FProperty* Property = Function->FindPropertyByName(Spec.Name);
			if (!Property)
			{
				OutError = ContractChangedError(Contract, FString::Printf(TEXT("%s has no parameter '%s'"), *Function->GetName(), *Spec.Name.ToString()));
				return false;
			}
			if (Spec.Type && !Property->IsA(Spec.Type))
			{
				OutError = ContractChangedError(Contract, FString::Printf(TEXT("%s parameter '%s' is %s, expected %s"),
					*Function->GetName(), *Spec.Name.ToString(), *Property->GetClass()->GetName(), *Spec.Type->GetName()));
				return false;
			}
		}
		return true;
	}

	// Find a static UFUNCTION on Class and verify its parameter contract.
	inline UFunction* FindStaticFunctionChecked(UClass* Class, FName FunctionName, TConstArrayView<FParamSpec> Expected, const TCHAR* Contract, FString& OutError)
	{
		UFunction* Function = Class ? Class->FindFunctionByName(FunctionName) : nullptr;
		if (!Function)
		{
			OutError = ContractChangedError(Contract, FString::Printf(TEXT("%s was not found on %s"),
				*FunctionName.ToString(), Class ? *Class->GetPathName() : TEXT("<null class>")));
			return nullptr;
		}
		if (!Function->HasAnyFunctionFlags(FUNC_Static))
		{
			OutError = ContractChangedError(Contract, FString::Printf(TEXT("%s is no longer static"), *FunctionName.ToString()));
			return nullptr;
		}
		return CheckFunctionParams(Function, Expected, Contract, OutError) ? Function : nullptr;
	}

	// Find an instance UFUNCTION on Object's class and verify its contract.
	inline UFunction* FindMemberFunctionChecked(UObject* Object, FName FunctionName, TConstArrayView<FParamSpec> Expected, const TCHAR* Contract, FString& OutError)
	{
		UFunction* Function = Object ? Object->FindFunction(FunctionName) : nullptr;
		if (!Function)
		{
			OutError = ContractChangedError(Contract, FString::Printf(TEXT("%s was not found on %s"),
				*FunctionName.ToString(), Object ? *Object->GetClass()->GetPathName() : TEXT("<null object>")));
			return nullptr;
		}
		return CheckFunctionParams(Function, Expected, Contract, OutError) ? Function : nullptr;
	}

	// Parameter block + typed setters/getters for one ProcessEvent call. For a
	// static function pass the class default object as Target.
	class FInvocation
	{
	public:
		FInvocation(UObject* InTarget, UFunction* InFunction)
			: Target(InTarget)
			, Function(InFunction)
			, Params(InFunction)
		{
		}

		FInvocation(const FInvocation&) = delete;
		FInvocation& operator=(const FInvocation&) = delete;

		bool IsValid() const { return Target && Function && Params.IsValid(); }
		void* Memory() { return Params.GetStructMemory(); }
		const void* Memory() const { return Params.GetStructMemory(); }
		UFunction* GetFunction() const { return Function; }

		bool SetObject(FName Name, UObject* Value, FString& OutError)
		{
			FObjectPropertyBase* Property = Find<FObjectPropertyBase>(Name, TEXT("object"), OutError);
			if (!Property) return false;
			if (Value && Property->PropertyClass && !Value->IsA(Property->PropertyClass))
			{
				OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("parameter '%s' expects %s, got %s"),
					*Name.ToString(), *Property->PropertyClass->GetName(), *Value->GetClass()->GetName()));
				return false;
			}
			Property->SetObjectPropertyValue_InContainer(Memory(), Value);
			return true;
		}

		bool SetInt(FName Name, int64 Value, FString& OutError)
		{
			FNumericProperty* Property = Find<FNumericProperty>(Name, TEXT("numeric"), OutError);
			if (!Property || !Property->IsInteger())
			{
				if (Property) OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("parameter '%s' is not an integer"), *Name.ToString()));
				return false;
			}
			Property->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Memory()), Value);
			return true;
		}

		bool SetFloat(FName Name, double Value, FString& OutError)
		{
			FNumericProperty* Property = Find<FNumericProperty>(Name, TEXT("numeric"), OutError);
			if (!Property || !Property->IsFloatingPoint())
			{
				if (Property) OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("parameter '%s' is not floating point"), *Name.ToString()));
				return false;
			}
			Property->SetFloatingPointPropertyValue(Property->ContainerPtrToValuePtr<void>(Memory()), Value);
			return true;
		}

		bool SetBool(FName Name, bool Value, FString& OutError)
		{
			FBoolProperty* Property = Find<FBoolProperty>(Name, TEXT("bool"), OutError);
			if (!Property) return false;
			Property->SetPropertyValue_InContainer(Memory(), Value);
			return true;
		}

		bool SetString(FName Name, const FString& Value, FString& OutError)
		{
			FStrProperty* Property = Find<FStrProperty>(Name, TEXT("string"), OutError);
			if (!Property) return false;
			Property->SetPropertyValue_InContainer(Memory(), Value);
			return true;
		}

		bool SetName(FName Name, FName Value, FString& OutError)
		{
			FNameProperty* Property = Find<FNameProperty>(Name, TEXT("name"), OutError);
			if (!Property) return false;
			Property->SetPropertyValue_InContainer(Memory(), Value);
			return true;
		}

		// Copy a USTRUCT value into a struct parameter. The struct is matched by
		// name and size (not by StaticStruct() identity) so the same helper
		// works for engine USTRUCTs whose Z_Construct_UScriptStruct_* is not
		// exported; callers whose struct is exported may compare
		// Property->Struct == FMyStruct::StaticStruct() themselves.
		bool SetStruct(FName Name, const TCHAR* StructName, const void* Value, int32 ValueSize, FString& OutError)
		{
			FStructProperty* Property = Find<FStructProperty>(Name, TEXT("struct"), OutError);
			if (!Property) return false;
			if (!Property->Struct || Property->Struct->GetName() != StructName || Property->Struct->GetStructureSize() != ValueSize)
			{
				OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("parameter '%s' is not struct %s of %d bytes"),
					*Name.ToString(), StructName, ValueSize));
				return false;
			}
			Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(Memory()), Value);
			return true;
		}

		void Invoke()
		{
			if (IsValid())
			{
				Target->ProcessEvent(Function, Memory());
			}
		}

		bool GetBool(FName Name, bool& OutValue, FString& OutError)
		{
			FBoolProperty* Property = Find<FBoolProperty>(Name, TEXT("bool"), OutError);
			if (!Property) return false;
			OutValue = Property->GetPropertyValue_InContainer(Memory());
			return true;
		}

		bool GetInt(FName Name, int64& OutValue, FString& OutError)
		{
			FNumericProperty* Property = Find<FNumericProperty>(Name, TEXT("numeric"), OutError);
			if (!Property || !Property->IsInteger()) return false;
			OutValue = Property->GetSignedIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Memory()));
			return true;
		}

		bool GetFloat(FName Name, double& OutValue, FString& OutError)
		{
			FNumericProperty* Property = Find<FNumericProperty>(Name, TEXT("numeric"), OutError);
			if (!Property || !Property->IsFloatingPoint()) return false;
			OutValue = Property->GetFloatingPointPropertyValue(Property->ContainerPtrToValuePtr<void>(Memory()));
			return true;
		}

		bool GetString(FName Name, FString& OutValue, FString& OutError)
		{
			FStrProperty* Property = Find<FStrProperty>(Name, TEXT("string"), OutError);
			if (!Property) return false;
			OutValue = Property->GetPropertyValue_InContainer(Memory());
			return true;
		}

		UObject* GetObject(FName Name, FString& OutError)
		{
			FObjectPropertyBase* Property = Find<FObjectPropertyBase>(Name, TEXT("object"), OutError);
			return Property ? Property->GetObjectPropertyValue_InContainer(Memory()) : nullptr;
		}

		bool GetStruct(FName Name, const TCHAR* StructName, void* OutValue, int32 ValueSize, FString& OutError)
		{
			FStructProperty* Property = Find<FStructProperty>(Name, TEXT("struct"), OutError);
			if (!Property) return false;
			if (!Property->Struct || Property->Struct->GetName() != StructName || Property->Struct->GetStructureSize() != ValueSize)
			{
				OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("parameter '%s' is not struct %s of %d bytes"),
					*Name.ToString(), StructName, ValueSize));
				return false;
			}
			Property->CopyCompleteValue(OutValue, Property->ContainerPtrToValuePtr<void>(Memory()));
			return true;
		}

	private:
		template <typename TProperty>
		TProperty* Find(FName Name, const TCHAR* Kind, FString& OutError)
		{
			if (!Function)
			{
				OutError = ContractChangedError(TEXT("Engine"), TEXT("no function bound"));
				return nullptr;
			}
			TProperty* Property = CastField<TProperty>(Function->FindPropertyByName(Name));
			if (!Property)
			{
				OutError = ContractChangedError(TEXT("Engine"), FString::Printf(TEXT("%s has no %s parameter '%s'"),
					*Function->GetName(), Kind, *Name.ToString()));
			}
			return Property;
		}

		UObject* Target = nullptr;
		UFunction* Function = nullptr;
		FStructOnScope Params;
	};
}
