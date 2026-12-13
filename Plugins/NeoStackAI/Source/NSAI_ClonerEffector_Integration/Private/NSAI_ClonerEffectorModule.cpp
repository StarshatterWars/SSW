#ifndef WITH_NSAI_CLONEREFFECTOR_INTEGRATION
#define WITH_NSAI_CLONEREFFECTOR_INTEGRATION 0
#endif
#if WITH_NSAI_CLONEREFFECTOR_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"

#include "Cloner/CEClonerActor.h"
#include "Cloner/CEClonerComponent.h"
#include "Cloner/Extensions/CEClonerEffectorExtension.h"
#include "Cloner/Extensions/CEClonerExtensionBase.h"
#include "Cloner/Layouts/CEClonerLayoutBase.h"
#include "Components/DynamicMeshComponent.h"
#include "Editor.h"
#include "Effector/CEEffectorActor.h"
#include "Effector/CEEffectorComponent.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
#include "Effector/Effects/CEEffectorEffectBase.h"
#endif
#include "Effector/Modes/CEEffectorModeBase.h"
#include "Effector/Types/CEEffectorTypeBase.h"
#include "Components/SceneComponent.h"
#include "DynamicMeshActor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "ScopedTransaction.h"
#include "UDynamicMesh.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#include "Utilities/CEClonerLibrary.h"
#include "Utilities/CEEffectorLibrary.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* ClonerEffectorExtensionId = TEXT("neostack.cloner_effector");

	FNeoStackExtensionDescriptor BuildClonerEffectorDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = ClonerEffectorExtensionId;
		Descriptor.DisplayName = TEXT("Cloner Effector");
		Descriptor.ModuleName = TEXT("NSAI_ClonerEffector_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("motion-design");
		Descriptor.Description = TEXT("Author Motion Design Cloners and Effectors from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("motion-design"), TEXT("cloner"), TEXT("effector") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	FString ToFString(const std::string& Value)
	{
		return UTF8_TO_TCHAR(Value.c_str());
	}

	void GetClonerLayoutNamesCompat(TSet<FName>& OutNames)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		UCEClonerLibrary::GetClonerLayoutNames(OutNames);
	#else
		TSet<TSubclassOf<UCEClonerLayoutBase>> Classes;
		UCEClonerLibrary::GetClonerLayoutClasses(Classes);
		for (const TSubclassOf<UCEClonerLayoutBase>& LayoutClass : Classes)
		{
			FName LayoutName;
			if (UCEClonerLibrary::GetClonerLayoutName(LayoutClass, LayoutName) && !LayoutName.IsNone())
			{
				OutNames.Add(LayoutName);
			}
		}
	#endif
	}

	void GetEffectorTypeNamesCompat(TSet<FName>& OutNames)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		UCEEffectorLibrary::GetEffectorTypeNames(OutNames);
	#else
		TSet<TSubclassOf<UCEEffectorTypeBase>> Classes;
		UCEEffectorLibrary::GetEffectorTypeClasses(Classes);
		for (const TSubclassOf<UCEEffectorTypeBase>& TypeClass : Classes)
		{
			if (const UCEEffectorTypeBase* Type = TypeClass ? TypeClass->GetDefaultObject<UCEEffectorTypeBase>() : nullptr)
			{
				if (!Type->GetExtensionName().IsNone())
				{
					OutNames.Add(Type->GetExtensionName());
				}
			}
		}
	#endif
	}

	FName GetTreeBehaviorNameCompat(const UCEClonerComponent* Cloner)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Cloner ? Cloner->GetTreeBehaviorName() : NAME_None;
	#else
		return NAME_None;
	#endif
	}

	FVector GetGlobalScaleCompat(const UCEClonerComponent* Cloner)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Cloner ? Cloner->GetGlobalScale() : FVector::OneVector;
	#else
		return FVector::OneVector;
	#endif
	}

	FRotator GetGlobalRotationCompat(const UCEClonerComponent* Cloner)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Cloner ? Cloner->GetGlobalRotation() : FRotator::ZeroRotator;
	#else
		return FRotator::ZeroRotator;
	#endif
	}

	bool SetGlobalScaleCompat(UCEClonerComponent* Cloner, const FVector& Scale)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		Cloner->SetGlobalScale(Scale);
		return true;
	#else
		return false;
	#endif
	}

	bool SetGlobalRotationCompat(UCEClonerComponent* Cloner, const FRotator& Rotation)
	{
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		Cloner->SetGlobalRotation(Rotation);
		return true;
	#else
		return false;
	#endif
	}

	FVector TableToVector(const sol::table& Table, const FVector& DefaultValue)
	{
		return FVector(
			Table.get_or("x", Table.get_or("X", DefaultValue.X)),
			Table.get_or("y", Table.get_or("Y", DefaultValue.Y)),
			Table.get_or("z", Table.get_or("Z", DefaultValue.Z)));
	}

	FRotator TableToRotator(const sol::table& Table, const FRotator& DefaultValue)
	{
		return FRotator(
			Table.get_or("pitch", Table.get_or("Pitch", DefaultValue.Pitch)),
			Table.get_or("yaw", Table.get_or("Yaw", DefaultValue.Yaw)),
			Table.get_or("roll", Table.get_or("Roll", DefaultValue.Roll)));
	}

	FLinearColor TableToColor(const sol::table& Table, const FLinearColor& DefaultValue)
	{
		return FLinearColor(
			Table.get_or("r", Table.get_or("R", DefaultValue.R)),
			Table.get_or("g", Table.get_or("G", DefaultValue.G)),
			Table.get_or("b", Table.get_or("B", DefaultValue.B)),
			Table.get_or("a", Table.get_or("A", DefaultValue.A)));
	}

	UCEClonerComponent* FindCloner(AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UCEClonerComponent>() : nullptr;
	}

	UCEEffectorComponent* FindEffector(AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UCEEffectorComponent>() : nullptr;
	}

	bool AddObjectToObjectArrayProperty(UObject* Owner, const TCHAR* PropertyName, UObject* Object)
	{
		if (!Owner || !Object)
		{
			return false;
		}

		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(Owner->GetClass(), PropertyName);
		if (!ArrayProperty || !CastField<FObjectPropertyBase>(ArrayProperty->Inner))
		{
			return false;
		}

		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Owner));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			UObject* Existing = CastFieldChecked<FObjectPropertyBase>(ArrayProperty->Inner)->GetObjectPropertyValue(Helper.GetRawPtr(Index));
			if (Existing == Object)
			{
				return true;
			}
		}

		const int32 NewIndex = Helper.AddValue();
		CastFieldChecked<FObjectPropertyBase>(ArrayProperty->Inner)->SetObjectPropertyValue(Helper.GetRawPtr(NewIndex), Object);
		return true;
	}

	bool SetObjectProperty(UObject* Owner, const TCHAR* PropertyName, UObject* Object)
	{
		if (!Owner)
		{
			return false;
		}

		FObjectPropertyBase* ObjectProperty = FindFProperty<FObjectPropertyBase>(Owner->GetClass(), PropertyName);
		if (!ObjectProperty)
		{
			return false;
		}

		ObjectProperty->SetObjectPropertyValue(ObjectProperty->ContainerPtrToValuePtr<void>(Owner), Object);
		return true;
	}

	UObject* FindObjectInObjectArrayProperty(UObject* Owner, const TCHAR* PropertyName, const TFunctionRef<bool(UObject*)>& Predicate)
	{
		if (!Owner)
		{
			return nullptr;
		}

		FArrayProperty* ArrayProperty = FindFProperty<FArrayProperty>(Owner->GetClass(), PropertyName);
		FObjectPropertyBase* ObjectInner = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (!ArrayProperty || !ObjectInner)
		{
			return nullptr;
		}

		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Owner));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			UObject* Object = ObjectInner->GetObjectPropertyValue(Helper.GetRawPtr(Index));
			if (Object && Predicate(Object))
			{
				return Object;
			}
		}
		return nullptr;
	}

	UCEClonerLayoutBase* FindOrCreateCurrentLayout(UCEClonerComponent* Cloner)
	{
		if (!Cloner)
		{
			return nullptr;
		}

		FName LayoutName = Cloner->GetLayoutName();
		if (LayoutName.IsNone())
		{
			TSet<FName> Names;
			GetClonerLayoutNamesCompat(Names);
			if (Names.Num() == 0)
			{
				return nullptr;
			}
			LayoutName = *Names.CreateConstIterator();
			Cloner->SetLayoutName(LayoutName);
		}

		if (UCEClonerLayoutBase* ActiveLayout = Cloner->GetActiveLayout())
		{
			if (ActiveLayout->GetLayoutName() == LayoutName)
			{
				return ActiveLayout;
			}
		}

		if (UObject* ExistingLayoutObject = FindObjectInObjectArrayProperty(Cloner, TEXT("LayoutInstances"),
			[LayoutName](UObject* Object)
			{
				UCEClonerLayoutBase* Layout = Cast<UCEClonerLayoutBase>(Object);
				return Layout && Layout->GetLayoutName() == LayoutName;
			}))
		{
			UCEClonerLayoutBase* ExistingLayout = Cast<UCEClonerLayoutBase>(ExistingLayoutObject);
			SetObjectProperty(Cloner, TEXT("ActiveLayout"), ExistingLayout);
			return ExistingLayout;
		}

		TSet<TSubclassOf<UCEClonerLayoutBase>> LayoutClasses;
		UCEClonerLibrary::GetClonerLayoutClasses(LayoutClasses);
		for (const TSubclassOf<UCEClonerLayoutBase>& LayoutClass : LayoutClasses)
		{
			UClass* Class = LayoutClass.Get();
			if (!Class)
			{
				continue;
			}
			const UCEClonerLayoutBase* DefaultLayout = Class->GetDefaultObject<UCEClonerLayoutBase>();
			if (!DefaultLayout || DefaultLayout->GetLayoutName() != LayoutName)
			{
				continue;
			}

			UCEClonerLayoutBase* Layout = NewObject<UCEClonerLayoutBase>(Cloner, Class, NAME_None, RF_Transactional);
			if (!Layout)
			{
				return nullptr;
			}
			AddObjectToObjectArrayProperty(Cloner, TEXT("LayoutInstances"), Layout);
			SetObjectProperty(Cloner, TEXT("ActiveLayout"), Layout);
			return Layout;
		}

		return nullptr;
	}

	UCEClonerEffectorExtension* FindOrCreateEffectorExtension(UCEClonerComponent* Cloner)
	{
		if (!Cloner)
		{
			return nullptr;
		}

		for (UCEClonerExtensionBase* Extension : Cloner->GetActiveExtensions())
		{
			if (UCEClonerEffectorExtension* EffectorExtension = Cast<UCEClonerEffectorExtension>(Extension))
			{
				return EffectorExtension;
			}
		}

		if (UObject* ExistingExtensionObject = FindObjectInObjectArrayProperty(Cloner, TEXT("ExtensionInstances"),
			[](UObject* Object)
			{
				return Cast<UCEClonerEffectorExtension>(Object) != nullptr;
			}))
		{
			UCEClonerEffectorExtension* ExistingExtension = Cast<UCEClonerEffectorExtension>(ExistingExtensionObject);
			AddObjectToObjectArrayProperty(Cloner, TEXT("ActiveExtensions"), ExistingExtension);
			return ExistingExtension;
		}

		Cloner->Modify();
		UCEClonerEffectorExtension* NewExtension = NewObject<UCEClonerEffectorExtension>(Cloner, UCEClonerEffectorExtension::StaticClass(), NAME_None, RF_Transactional);
		if (!NewExtension)
		{
			return nullptr;
		}

		AddObjectToObjectArrayProperty(Cloner, TEXT("ExtensionInstances"), NewExtension);
		AddObjectToObjectArrayProperty(Cloner, TEXT("ActiveExtensions"), NewExtension);
		return NewExtension;
	}

	bool MatchesClonerExtension(UCEClonerExtensionBase* Extension, const FString& Identifier)
	{
		if (!Extension)
		{
			return false;
		}

		if (Extension->GetExtensionName().ToString().Equals(Identifier, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (Extension->GetClass()->GetName().Equals(Identifier, ESearchCase::IgnoreCase))
		{
			return true;
		}
		return Extension->GetClass()->GetPathName().Equals(Identifier, ESearchCase::IgnoreCase);
	}

	UClass* FindClonerExtensionClass(const FString& Identifier)
	{
		TSet<TSubclassOf<UCEClonerExtensionBase>> Classes;
		UCEClonerLibrary::GetClonerExtensionClasses(Classes);
		for (const TSubclassOf<UCEClonerExtensionBase>& ClassRef : Classes)
		{
			UClass* Class = ClassRef.Get();
			if (!Class)
			{
				continue;
			}

			const UCEClonerExtensionBase* DefaultExtension = Class->GetDefaultObject<UCEClonerExtensionBase>();
			if ((DefaultExtension && DefaultExtension->GetExtensionName().ToString().Equals(Identifier, ESearchCase::IgnoreCase))
				|| Class->GetName().Equals(Identifier, ESearchCase::IgnoreCase)
				|| Class->GetPathName().Equals(Identifier, ESearchCase::IgnoreCase))
			{
				return Class;
			}
		}

		return nullptr;
	}

	UCEClonerExtensionBase* FindOrCreateClonerExtension(UCEClonerComponent* Cloner, const FString& Identifier)
	{
		if (!Cloner)
		{
			return nullptr;
		}

		for (UCEClonerExtensionBase* Extension : Cloner->GetActiveExtensions())
		{
			if (MatchesClonerExtension(Extension, Identifier))
			{
				return Extension;
			}
		}

		if (UObject* ExistingExtensionObject = FindObjectInObjectArrayProperty(Cloner, TEXT("ExtensionInstances"),
			[&Identifier](UObject* Object)
			{
				return MatchesClonerExtension(Cast<UCEClonerExtensionBase>(Object), Identifier);
			}))
		{
			UCEClonerExtensionBase* ExistingExtension = Cast<UCEClonerExtensionBase>(ExistingExtensionObject);
			AddObjectToObjectArrayProperty(Cloner, TEXT("ActiveExtensions"), ExistingExtension);
			return ExistingExtension;
		}

		UClass* ExtensionClass = FindClonerExtensionClass(Identifier);
		if (!ExtensionClass)
		{
			return nullptr;
		}

		Cloner->Modify();
		UCEClonerExtensionBase* NewExtension = NewObject<UCEClonerExtensionBase>(Cloner, ExtensionClass, NAME_None, RF_Transactional);
		if (!NewExtension)
		{
			return nullptr;
		}

		AddObjectToObjectArrayProperty(Cloner, TEXT("ExtensionInstances"), NewExtension);
		AddObjectToObjectArrayProperty(Cloner, TEXT("ActiveExtensions"), NewExtension);
		return NewExtension;
	}

	sol::table NameSetToTable(sol::state_view Lua, const TSet<FName>& Names)
	{
		sol::table Result = Lua.create_table();
		int32 Index = 0;
		for (const FName& Name : Names)
		{
			Result[++Index] = TCHAR_TO_UTF8(*Name.ToString());
		}
		return Result;
	}

	template<typename BaseClass>
	sol::table ClassSetToTable(sol::state_view Lua, const TSet<TSubclassOf<BaseClass>>& Classes)
	{
		sol::table Result = Lua.create_table();
		int32 Index = 0;
		for (const TSubclassOf<BaseClass>& ClassRef : Classes)
		{
			UClass* Class = ClassRef.Get();
			if (!Class)
			{
				continue;
			}

			sol::table Entry = Lua.create_table();
			Entry["index"] = ++Index;
			Entry["class"] = TCHAR_TO_UTF8(*Class->GetName());
			Entry["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
			if (const UCEClonerExtensionBase* DefaultClonerExtension = Cast<UCEClonerExtensionBase>(Class->GetDefaultObject()))
			{
				Entry["extension_name"] = TCHAR_TO_UTF8(*DefaultClonerExtension->GetExtensionName().ToString());
			}
			if (const UCEEffectorExtensionBase* DefaultEffectorExtension = Cast<UCEEffectorExtensionBase>(Class->GetDefaultObject()))
			{
				Entry["extension_name"] = TCHAR_TO_UTF8(*DefaultEffectorExtension->GetExtensionName().ToString());
			}
			Result[Index] = Entry;
		}
		return Result;
	}

	sol::table ObjectSummary(sol::state_view Lua, UObject* Object)
	{
		sol::table Result = Lua.create_table();
		if (!Object)
		{
			Result["valid"] = false;
			return Result;
		}

		Result["valid"] = true;
		Result["class"] = TCHAR_TO_UTF8(*Object->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Object->GetPathName());
		if (UCEClonerLayoutBase* Layout = Cast<UCEClonerLayoutBase>(Object))
		{
			Result["layout_name"] = TCHAR_TO_UTF8(*Layout->GetLayoutName().ToString());
			Result["active"] = Layout->IsLayoutActive();
		}
		if (UCEClonerExtensionBase* Extension = Cast<UCEClonerExtensionBase>(Object))
		{
			Result["extension_name"] = TCHAR_TO_UTF8(*Extension->GetExtensionName().ToString());
			Result["active"] = Extension->IsExtensionActive();
		}
		if (UCEEffectorExtensionBase* Extension = Cast<UCEEffectorExtensionBase>(Object))
		{
			Result["extension_name"] = TCHAR_TO_UTF8(*Extension->GetExtensionName().ToString());
			Result["active"] = Extension->IsExtensionActive();
		}
		Result["properties"] = NeoLuaProperty::ReadAsTable(Object, Lua);
		return Result;
	}

	bool ApplySolValueWithSetter(UObject* Target, FProperty* Property, const sol::object& Value, FString& OutError)
	{
		if (!Target || !Property)
		{
			OutError = TEXT("null target or property");
			return false;
		}

		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Target);
		if (!ValuePtr)
		{
			OutError = FString::Printf(TEXT("property '%s' has no value pointer"), *Property->GetName());
			return false;
		}

		if (Value.is<std::string>())
		{
			FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			if (ObjectProperty && ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(AActor::StaticClass()))
			{
				UWorld* World = GetEditorWorld();
				AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ToFString(Value.as<std::string>()));
				if (!Actor || !Actor->IsA(ObjectProperty->PropertyClass))
				{
					OutError = FString::Printf(TEXT("actor '%s' not found or not assignable to '%s'"),
						*ToFString(Value.as<std::string>()),
						*ObjectProperty->PropertyClass->GetName());
					return false;
				}

				TArray<uint8> Scratch;
				Scratch.SetNumUninitialized(Property->GetSize());
				void* ScratchPtr = Scratch.GetData();
				Property->InitializeValue(ScratchPtr);
				Property->CopyCompleteValue(ScratchPtr, ValuePtr);
				ObjectProperty->SetObjectPropertyValue(ScratchPtr, Actor);
				if (Property->HasSetter())
				{
					Property->CallSetter(Target, ScratchPtr);
				}
				else
				{
					Property->CopyCompleteValue(ValuePtr, ScratchPtr);
				}
				Property->DestroyValue(ScratchPtr);
				return true;
			}
		}

		NeoLuaProperty::FPropertyValueInput Input;
		if (Value.is<bool>())
		{
			Input.bIsBool = true;
			Input.BoolValue = Value.as<bool>();
			return NeoLuaProperty::SetPropertyValue(Property, ValuePtr, Target, Input, OutError);
		}
		if (Value.is<double>())
		{
			Input.bIsNumber = true;
			Input.NumberValue = Value.as<double>();
			return NeoLuaProperty::SetPropertyValue(Property, ValuePtr, Target, Input, OutError);
		}
		if (Value.is<std::string>())
		{
			Input.bIsString = true;
			Input.StringValue = ToFString(Value.as<std::string>());
			return NeoLuaProperty::SetPropertyValue(Property, ValuePtr, Target, Input, OutError);
		}

		TArray<uint8> Scratch;
		Scratch.SetNumUninitialized(Property->GetSize());
		void* ScratchPtr = Scratch.GetData();
		Property->InitializeValue(ScratchPtr);
		Property->CopyCompleteValue(ScratchPtr, ValuePtr);

		// Array elements are not standalone editor properties and often lack CPF_Edit even
		// when the owning array is editable. Parse the whole array into scratch memory,
		// then commit the top-level array through the setter/editor change path below.
		UObject* ParseOwner = CastField<FArrayProperty>(Property) ? nullptr : Target;
		const bool bParsed = NeoLuaProperty::ApplySolValueToProperty(Property, ScratchPtr, ParseOwner, Value, OutError);
		if (bParsed)
		{
			NeoLuaProperty::ClampNumericPropertyValueFromMetaData(Property, ScratchPtr);
			if (Property->HasSetter())
			{
				Property->CallSetter(Target, ScratchPtr);
			}
			else
			{
				Property->CopyCompleteValue(ValuePtr, ScratchPtr);
			}
		}

		Property->DestroyValue(ScratchPtr);
		return bParsed;
	}

	sol::table ConfigureWorkflowObject(sol::state_view Lua, UObject* Target, const sol::table& Params, AActor* OwningActor)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = Target != nullptr;
		if (!Target)
		{
			Result["applied_count"] = 0;
			return Result;
		}

		Target->Modify();
		int32 AppliedCount = 0;
		sol::table Warnings = Lua.create_table();
		int32 WarningCount = 0;

		for (auto& KV : Params)
		{
			if (!KV.first.is<std::string>())
			{
				continue;
			}

			const FString Key = ToFString(KV.first.as<std::string>());
			FProperty* Property = NeoLuaProperty::FindPropertyByName(Target->GetClass(), Key);
			if (!Property)
			{
				Warnings[++WarningCount] = TCHAR_TO_UTF8(*FString::Printf(TEXT("unknown property '%s'"), *Key));
				continue;
			}
			if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditConst))
			{
				Warnings[++WarningCount] = TCHAR_TO_UTF8(*FString::Printf(TEXT("non-editable property '%s'"), *Key));
				continue;
			}

			FString Error;
			Target->PreEditChange(Property);
			if (ApplySolValueWithSetter(Target, Property, KV.second, Error))
			{
				FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet);
				Target->PostEditChangeProperty(ChangeEvent);
				++AppliedCount;
			}
			else
			{
				Warnings[++WarningCount] = TCHAR_TO_UTF8(*FString::Printf(TEXT("'%s': %s"), *Key, *Error));
			}
		}

		if (OwningActor)
		{
			OwningActor->Modify();
			OwningActor->MarkPackageDirty();
		}

		Result = ObjectSummary(Lua, Target);
		Result["applied_count"] = AppliedCount;
		Result["warning_count"] = WarningCount;
		Result["warnings"] = Warnings;
		return Result;
	}

		bool MatchesEffectorExtension(UCEEffectorExtensionBase* Extension, const FString& Identifier)
		{
			if (!Extension)
			{
				return false;
		}

		if (Extension->GetExtensionName().ToString().Equals(Identifier, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (Extension->GetClass()->GetName().Equals(Identifier, ESearchCase::IgnoreCase))
		{
			return true;
			}
			return Extension->GetClass()->GetPathName().Equals(Identifier, ESearchCase::IgnoreCase);
		}

		bool ForceUpdateCloner(UCEClonerComponent* Cloner, FLuaSessionData& Session)
		{
			if (!Cloner)
			{
				return false;
			}

			Cloner->Modify();
			if (UFunction* ForceUpdateFunction = Cloner->FindFunction(TEXT("ForceUpdateCloner")))
			{
				Cloner->ProcessEvent(ForceUpdateFunction, nullptr);
				return true;
			}

			Session.Log(TEXT("[FAIL] cloner_effector_actor -> ForceUpdateCloner function unavailable"));
			return false;
		}
	
		void AddClonerAttachmentInfo(sol::state_view Lua, sol::table& Result, UCEClonerComponent* Cloner)
	{
		Result["attachment_count"] = 0;
		Result["root_actor_count"] = 0;
		Result["root_actors"] = Lua.create_table();

		if (!Cloner)
		{
			return;
		}

		FStructProperty* TreeProperty = FindFProperty<FStructProperty>(Cloner->GetClass(), TEXT("ClonerTree"));
		if (!TreeProperty || !TreeProperty->Struct)
		{
			return;
		}

		void* TreePtr = TreeProperty->ContainerPtrToValuePtr<void>(Cloner);
		if (!TreePtr)
		{
			return;
		}

		if (FMapProperty* ItemMapProperty = FindFProperty<FMapProperty>(TreeProperty->Struct, TEXT("ItemAttachmentMap")))
		{
			FScriptMapHelper ItemMapHelper(ItemMapProperty, ItemMapProperty->ContainerPtrToValuePtr<void>(TreePtr));
			Result["attachment_count"] = ItemMapHelper.Num();
		}

		FArrayProperty* RootArrayProperty = FindFProperty<FArrayProperty>(TreeProperty->Struct, TEXT("RootItemAttachments"));
		FStructProperty* RootItemProperty = RootArrayProperty ? CastField<FStructProperty>(RootArrayProperty->Inner) : nullptr;
		if (!RootArrayProperty || !RootItemProperty || !RootItemProperty->Struct)
		{
			return;
		}

		FObjectPropertyBase* RootActorProperty = FindFProperty<FObjectPropertyBase>(RootItemProperty->Struct, TEXT("RootActor"));
		if (!RootActorProperty)
		{
			return;
		}

		FScriptArrayHelper RootArrayHelper(RootArrayProperty, RootArrayProperty->ContainerPtrToValuePtr<void>(TreePtr));
		sol::table RootActors = Lua.create_table();
		int32 RootActorCount = 0;
		for (int32 Index = 0; Index < RootArrayHelper.Num(); ++Index)
		{
			void* RootItemPtr = RootArrayHelper.GetRawPtr(Index);
			AActor* RootActor = Cast<AActor>(RootActorProperty->GetObjectPropertyValue(RootActorProperty->ContainerPtrToValuePtr<void>(RootItemPtr)));
			if (!IsValid(RootActor))
			{
				continue;
			}

			sol::table RootActorInfo = Lua.create_table();
			RootActorInfo["label"] = TCHAR_TO_UTF8(*RootActor->GetActorLabel());
			RootActorInfo["name"] = TCHAR_TO_UTF8(*RootActor->GetName());
			RootActorInfo["class"] = TCHAR_TO_UTF8(*RootActor->GetClass()->GetName());
			RootActors[++RootActorCount] = RootActorInfo;
		}

		Result["root_actor_count"] = RootActorCount;
		Result["root_actors"] = RootActors;
	}

	sol::table ClonerInfo(sol::state_view Lua, AActor* Actor, UCEClonerComponent* Cloner)
	{
		sol::table Result = Lua.create_table();
		Result["kind"] = "cloner";
		Result["actor"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		Result["has_component"] = Cloner != nullptr;
		if (!Cloner)
		{
			return Result;
		}

		Result["component"] = TCHAR_TO_UTF8(*Cloner->GetName());
		Result["enabled"] = Cloner->GetEnabled();
		Result["seed"] = Cloner->GetSeed();
		Result["layout_name"] = TCHAR_TO_UTF8(*Cloner->GetLayoutName().ToString());
		Result["mesh_count"] = Cloner->GetMeshCount();
#if WITH_EDITOR
		Result["tree_behavior_name"] = TCHAR_TO_UTF8(*GetTreeBehaviorNameCompat(Cloner).ToString());
#endif
		AddClonerAttachmentInfo(Lua, Result, Cloner);

		const FVector Scale = GetGlobalScaleCompat(Cloner);
		sol::table ScaleTable = Lua.create_table();
		ScaleTable["x"] = Scale.X;
		ScaleTable["y"] = Scale.Y;
		ScaleTable["z"] = Scale.Z;
		Result["global_scale"] = ScaleTable;

		const FRotator Rotation = GetGlobalRotationCompat(Cloner);
		sol::table RotationTable = Lua.create_table();
		RotationTable["pitch"] = Rotation.Pitch;
		RotationTable["yaw"] = Rotation.Yaw;
		RotationTable["roll"] = Rotation.Roll;
		Result["global_rotation"] = RotationTable;

		const FLinearColor Color = Cloner->GetColor();
		sol::table ColorTable = Lua.create_table();
		ColorTable["r"] = Color.R;
		ColorTable["g"] = Color.G;
		ColorTable["b"] = Color.B;
		ColorTable["a"] = Color.A;
		Result["color"] = ColorTable;

		UCEClonerLayoutBase* ActiveLayout = Cloner->GetActiveLayout();
		Result["active_layout"] = ObjectSummary(Lua, ActiveLayout);

		sol::table Extensions = Lua.create_table();
		int32 ExtensionCount = 0;
		for (UCEClonerExtensionBase* Extension : Cloner->GetActiveExtensions())
		{
			Extensions[++ExtensionCount] = ObjectSummary(Lua, Extension);
		}
		Result["extension_count"] = ExtensionCount;
		Result["extensions"] = Extensions;

		if (UCEClonerEffectorExtension* EffectorExtension = FindOrCreateEffectorExtension(Cloner))
		{
			Result["linked_effector_count"] = EffectorExtension->GetEffectorCount();
		}
		else
		{
			Result["linked_effector_count"] = 0;
		}

		Result["properties"] = NeoLuaProperty::ReadAsTable(Cloner, Lua);
		return Result;
	}

	sol::table EffectorInfo(sol::state_view Lua, AActor* Actor, UCEEffectorComponent* Effector)
	{
		sol::table Result = Lua.create_table();
		Result["kind"] = "effector";
		Result["actor"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		Result["has_component"] = Effector != nullptr;
		if (!Effector)
		{
			return Result;
		}

		Result["component"] = TCHAR_TO_UTF8(*Effector->GetName());
		Result["enabled"] = Effector->GetEnabled();
		Result["magnitude"] = Effector->GetMagnitude();
		Result["type_name"] = TCHAR_TO_UTF8(*Effector->GetTypeName().ToString());
		Result["mode_name"] = TCHAR_TO_UTF8(*Effector->GetModeName().ToString());
		Result["active_type"] = ObjectSummary(Lua, Effector->GetActiveType());
		Result["active_mode"] = ObjectSummary(Lua, Effector->GetActiveMode());

		sol::table Effects = Lua.create_table();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		const TConstArrayView<TObjectPtr<UCEEffectorEffectBase>> ActiveEffects = Effector->GetActiveEffects();
		for (int32 Index = 0; Index < ActiveEffects.Num(); ++Index)
		{
			Effects[Index + 1] = ObjectSummary(Lua, ActiveEffects[Index].Get());
		}
		Result["effect_count"] = ActiveEffects.Num();
#else
		Result["effect_count"] = 0;
#endif
		Result["effects"] = Effects;

		const FLinearColor Color = Effector->GetColor();
		sol::table ColorTable = Lua.create_table();
		ColorTable["r"] = Color.R;
		ColorTable["g"] = Color.G;
		ColorTable["b"] = Color.B;
		ColorTable["a"] = Color.A;
		Result["color"] = ColorTable;

#if WITH_EDITOR
		Result["visualizer_component_visible"] = Effector->GetVisualizerComponentVisible();
		Result["visualizer_sprite_visible"] = Effector->GetVisualizerSpriteVisible();

		sol::table Visualizers = Lua.create_table();
		int32 VisualizerCount = 0;
		int32 VisibleFlagVisualizerCount = 0;
		int32 EffectiveVisibleVisualizerCount = 0;
		int32 TotalVisualizerTriangles = 0;
		int32 TotalVisualizerVertices = 0;
		if (Actor)
		{
			TArray<UDynamicMeshComponent*> DynamicMeshComponents;
			Actor->GetComponents<UDynamicMeshComponent>(DynamicMeshComponents);
			for (UDynamicMeshComponent* DynamicMeshComponent : DynamicMeshComponents)
			{
				if (!DynamicMeshComponent || !DynamicMeshComponent->GetName().Contains(TEXT("VisualizerComponent")))
				{
					continue;
				}

				sol::table Visualizer = Lua.create_table();
				Visualizer["name"] = TCHAR_TO_UTF8(*DynamicMeshComponent->GetName());
				Visualizer["visible_flag"] = DynamicMeshComponent->GetVisibleFlag();
				Visualizer["visible"] = DynamicMeshComponent->IsVisible();
				Visualizer["hidden_in_game"] = static_cast<bool>(DynamicMeshComponent->bHiddenInGame);
				Visualizer["editor_only"] = static_cast<bool>(DynamicMeshComponent->bIsEditorOnly);
				Visualizer["triangle_count"] = 0;
				Visualizer["vertex_count"] = 0;

				if (UDynamicMesh* DynamicMesh = DynamicMeshComponent->GetDynamicMesh())
				{
					const int32 TriangleCount = DynamicMesh->GetTriangleCount();
					const int32 VertexCount = DynamicMesh->GetMeshRef().VertexCount();
					Visualizer["triangle_count"] = TriangleCount;
					Visualizer["vertex_count"] = VertexCount;
					TotalVisualizerTriangles += TriangleCount;
					TotalVisualizerVertices += VertexCount;
				}

				if (DynamicMeshComponent->GetVisibleFlag())
				{
					++VisibleFlagVisualizerCount;
				}
				if (DynamicMeshComponent->IsVisible())
				{
					++EffectiveVisibleVisualizerCount;
				}

				Visualizers[++VisualizerCount] = Visualizer;
			}
		}
		Result["visualizer_component_count"] = VisualizerCount;
		Result["visible_visualizer_component_count"] = VisibleFlagVisualizerCount;
		Result["effective_visible_visualizer_component_count"] = EffectiveVisibleVisualizerCount;
		Result["visualizer_mesh_triangle_count"] = TotalVisualizerTriangles;
		Result["visualizer_mesh_vertex_count"] = TotalVisualizerVertices;
		Result["visualizers"] = Visualizers;
#endif

		Result["properties"] = NeoLuaProperty::ReadAsTable(Effector, Lua);
		return Result;
	}

	sol::table ConvertedDynamicMeshActorSummary(sol::state_view Lua, ADynamicMeshActor* Actor)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = Actor != nullptr;
		if (!Actor)
		{
			return Result;
		}

		Result["label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
		Result["name"] = TCHAR_TO_UTF8(*Actor->GetName());
		Result["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Actor->GetPathName());

		UDynamicMeshComponent* DynamicMeshComponent = Actor->GetDynamicMeshComponent();
		Result["component_valid"] = DynamicMeshComponent != nullptr;
		Result["component"] = DynamicMeshComponent ? TCHAR_TO_UTF8(*DynamicMeshComponent->GetName()) : "";
		Result["material_count"] = DynamicMeshComponent ? DynamicMeshComponent->GetNumMaterials() : 0;
		Result["triangle_count"] = 0;
		Result["vertex_count"] = 0;

		if (DynamicMeshComponent)
		{
			if (UDynamicMesh* DynamicMesh = DynamicMeshComponent->GetDynamicMesh())
			{
				Result["triangle_count"] = DynamicMesh->GetTriangleCount();
				Result["vertex_count"] = DynamicMesh->GetMeshRef().VertexCount();
			}
		}

		return Result;
	}

	sol::table ConvertedActorSummary(sol::state_view Lua, AActor* Actor)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = Actor != nullptr;
		if (!Actor)
		{
			return Result;
		}

		Result["label"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
		Result["name"] = TCHAR_TO_UTF8(*Actor->GetName());
		Result["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Actor->GetPathName());
		Result["dynamic_mesh_triangle_count"] = 0;
		Result["dynamic_mesh_vertex_count"] = 0;
		Result["static_mesh_valid"] = false;
		Result["instanced_static_mesh_count"] = 0;
		Result["instanced_static_mesh_instance_count"] = 0;

		if (ADynamicMeshActor* DynamicMeshActor = Cast<ADynamicMeshActor>(Actor))
		{
			if (UDynamicMeshComponent* DynamicMeshComponent = DynamicMeshActor->GetDynamicMeshComponent())
			{
				Result["dynamic_mesh_component"] = TCHAR_TO_UTF8(*DynamicMeshComponent->GetName());
				if (UDynamicMesh* DynamicMesh = DynamicMeshComponent->GetDynamicMesh())
				{
					Result["dynamic_mesh_triangle_count"] = DynamicMesh->GetTriangleCount();
					Result["dynamic_mesh_vertex_count"] = DynamicMesh->GetMeshRef().VertexCount();
				}
			}
		}

		if (AStaticMeshActor* StaticMeshActor = Cast<AStaticMeshActor>(Actor))
		{
			if (UStaticMeshComponent* StaticMeshComponent = StaticMeshActor->GetStaticMeshComponent())
			{
				Result["static_mesh_component"] = TCHAR_TO_UTF8(*StaticMeshComponent->GetName());
				Result["static_mesh_valid"] = StaticMeshComponent->GetStaticMesh() != nullptr;
				Result["static_mesh"] = StaticMeshComponent->GetStaticMesh() ? TCHAR_TO_UTF8(*StaticMeshComponent->GetStaticMesh()->GetPathName()) : "";
			}
		}

		TArray<UInstancedStaticMeshComponent*> InstancedComponents;
		Actor->GetComponents<UInstancedStaticMeshComponent>(InstancedComponents);
		int32 InstanceCount = 0;
		for (const UInstancedStaticMeshComponent* InstancedComponent : InstancedComponents)
		{
			if (InstancedComponent)
			{
				InstanceCount += InstancedComponent->GetInstanceCount();
			}
		}
		Result["instanced_static_mesh_count"] = InstancedComponents.Num();
		Result["instanced_static_mesh_instance_count"] = InstanceCount;

		return Result;
	}

	TSet<AActor*> CollectWorldActors(UWorld* World)
	{
		TSet<AActor*> Actors;
		if (!World)
		{
			return Actors;
		}

		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (IsValid(*It))
			{
				Actors.Add(*It);
			}
		}
		return Actors;
	}

	void BindClonerEffectorLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("cloner_effector_actor",
			[&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				UWorld* World = GetEditorWorld();
				if (!World)
				{
					Session.Log(TEXT("[FAIL] cloner_effector_actor -> no editor world"));
					return sol::lua_nil;
				}

				const FString ActorIdString = ToFString(ActorId);
				AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ActorIdString);
				if (!Actor)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor(\"%s\") -> actor not found"), *ActorIdString));
					return sol::lua_nil;
				}

				UCEClonerComponent* Cloner = FindCloner(Actor);
				UCEEffectorComponent* Effector = FindEffector(Actor);
				if (!Cloner && !Effector)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor(\"%s\") -> no cloner or effector component"), *ActorIdString));
					return sol::lua_nil;
				}

				TWeakObjectPtr<AActor> ActorPtr = Actor;
				TWeakObjectPtr<UCEClonerComponent> ClonerPtr = Cloner;
				TWeakObjectPtr<UCEEffectorComponent> EffectorPtr = Effector;

				sol::table Handle = LuaView.create_table();
				Handle["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());
				Handle["kind"] = Cloner ? "cloner" : "effector";

				Handle["info"] = [ActorPtr, ClonerPtr, EffectorPtr](sol::table, sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					if (UCEClonerComponent* CurrentCloner = ClonerPtr.Get())
					{
						return ClonerInfo(InnerLua, ActorPtr.Get(), CurrentCloner);
					}
					return EffectorInfo(InnerLua, ActorPtr.Get(), EffectorPtr.Get());
				};

				Handle["list"] = [](sol::table, const std::string& What, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					const FString WhatString = ToFString(What);
					if (WhatString.Equals(TEXT("layouts"), ESearchCase::IgnoreCase))
					{
						TSet<FName> Names;
						GetClonerLayoutNamesCompat(Names);
						return sol::make_object(InnerLua, NameSetToTable(InnerLua, Names));
					}
					if (WhatString.Equals(TEXT("layout_classes"), ESearchCase::IgnoreCase))
					{
						TSet<TSubclassOf<UCEClonerLayoutBase>> Classes;
						UCEClonerLibrary::GetClonerLayoutClasses(Classes);
						return sol::make_object(InnerLua, ClassSetToTable<UCEClonerLayoutBase>(InnerLua, Classes));
					}
					if (WhatString.Equals(TEXT("extension_classes"), ESearchCase::IgnoreCase))
					{
						TSet<TSubclassOf<UCEClonerExtensionBase>> Classes;
						UCEClonerLibrary::GetClonerExtensionClasses(Classes);
						return sol::make_object(InnerLua, ClassSetToTable<UCEClonerExtensionBase>(InnerLua, Classes));
					}
					if (WhatString.Equals(TEXT("effector_types"), ESearchCase::IgnoreCase))
					{
						TSet<FName> Names;
						GetEffectorTypeNamesCompat(Names);
						return sol::make_object(InnerLua, NameSetToTable(InnerLua, Names));
					}
					if (WhatString.Equals(TEXT("effector_type_classes"), ESearchCase::IgnoreCase))
					{
						TSet<TSubclassOf<UCEEffectorTypeBase>> Classes;
						UCEEffectorLibrary::GetEffectorTypeClasses(Classes);
						return sol::make_object(InnerLua, ClassSetToTable<UCEEffectorTypeBase>(InnerLua, Classes));
					}
					if (WhatString.Equals(TEXT("effector_mode_classes"), ESearchCase::IgnoreCase))
					{
						TSet<TSubclassOf<UCEEffectorModeBase>> Classes;
						UCEEffectorLibrary::GetEffectorModeClasses(Classes);
						return sol::make_object(InnerLua, ClassSetToTable<UCEEffectorModeBase>(InnerLua, Classes));
					}
					if (WhatString.Equals(TEXT("effector_effect_classes"), ESearchCase::IgnoreCase))
					{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
						TSet<TSubclassOf<UCEEffectorEffectBase>> Classes;
						UCEEffectorLibrary::GetEffectorEffectClasses(Classes);
						return sol::make_object(InnerLua, ClassSetToTable<UCEEffectorEffectBase>(InnerLua, Classes));
#else
						return sol::make_object(InnerLua, InnerLua.create_table());
#endif
					}
					return sol::lua_nil;
				};

				Handle["configure"] = [ActorPtr, ClonerPtr, EffectorPtr, &Session](sol::table, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					AActor* CurrentActor = ActorPtr.Get();
					if (!CurrentActor)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure -> actor no longer valid"));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureClonerEffector", "NeoStack: Configure Cloner Effector"));
					if (UCEClonerComponent* CurrentCloner = ClonerPtr.Get())
					{
						CurrentCloner->Modify();
						if (sol::optional<std::string> LayoutName = Params.get<sol::optional<std::string>>("layout_name"))
						{
							CurrentCloner->SetLayoutName(FName(*ToFString(LayoutName.value())));
						}
						if (sol::optional<bool> Enabled = Params.get<sol::optional<bool>>("enabled"))
						{
							CurrentCloner->SetEnabled(Enabled.value());
						}
						if (sol::optional<int> Seed = Params.get<sol::optional<int>>("seed"))
						{
							CurrentCloner->SetSeed(Seed.value());
						}
						if (sol::optional<sol::table> Color = Params.get<sol::optional<sol::table>>("color"))
						{
							CurrentCloner->SetColor(TableToColor(Color.value(), CurrentCloner->GetColor()));
						}
						if (sol::optional<sol::table> GlobalScale = Params.get<sol::optional<sol::table>>("global_scale"))
						{
							if (!SetGlobalScaleCompat(CurrentCloner, TableToVector(GlobalScale.value(), GetGlobalScaleCompat(CurrentCloner))))
							{
								Session.Log(TEXT("[FAIL] cloner configure -> global_scale requires UE 5.6 or newer"));
								return sol::lua_nil;
							}
						}
						if (sol::optional<sol::table> GlobalRotation = Params.get<sol::optional<sol::table>>("global_rotation"))
						{
							if (!SetGlobalRotationCompat(CurrentCloner, TableToRotator(GlobalRotation.value(), GetGlobalRotationCompat(CurrentCloner))))
							{
								Session.Log(TEXT("[FAIL] cloner configure -> global_rotation requires UE 5.6 or newer"));
								return sol::lua_nil;
							}
						}
						CurrentCloner->MarkRenderStateDirty();
						CurrentActor->MarkPackageDirty();
						return sol::make_object(InnerLua, ClonerInfo(InnerLua, CurrentActor, CurrentCloner));
					}

					if (UCEEffectorComponent* CurrentEffector = EffectorPtr.Get())
					{
						CurrentEffector->Modify();
						if (sol::optional<bool> Enabled = Params.get<sol::optional<bool>>("enabled"))
						{
							CurrentEffector->SetEnabled(Enabled.value());
						}
						if (sol::optional<double> Magnitude = Params.get<sol::optional<double>>("magnitude"))
						{
							CurrentEffector->SetMagnitude(static_cast<float>(Magnitude.value()));
						}
						if (sol::optional<sol::table> Color = Params.get<sol::optional<sol::table>>("color"))
						{
							CurrentEffector->SetColor(TableToColor(Color.value(), CurrentEffector->GetColor()));
						}
						if (sol::optional<std::string> TypeName = Params.get<sol::optional<std::string>>("type_name"))
						{
							CurrentEffector->SetTypeName(FName(*ToFString(TypeName.value())));
						}
						if (sol::optional<std::string> ModeName = Params.get<sol::optional<std::string>>("mode_name"))
						{
							CurrentEffector->SetModeName(FName(*ToFString(ModeName.value())));
						}
#if WITH_EDITOR
						if (sol::optional<bool> VisualizerComponentVisible = Params.get<sol::optional<bool>>("visualizer_component_visible"))
						{
							CurrentEffector->SetVisualizerComponentVisible(VisualizerComponentVisible.value());
						}
						if (sol::optional<bool> VisualizerSpriteVisible = Params.get<sol::optional<bool>>("visualizer_sprite_visible"))
						{
							CurrentEffector->SetVisualizerSpriteVisible(VisualizerSpriteVisible.value());
						}
#endif
						CurrentEffector->MarkRenderStateDirty();
						CurrentActor->MarkPackageDirty();
						return sol::make_object(InnerLua, EffectorInfo(InnerLua, CurrentActor, CurrentEffector));
					}

					Session.Log(TEXT("[FAIL] cloner_effector_actor:configure -> component no longer valid"));
					return sol::lua_nil;
				};

				Handle["configure_layout"] = [ActorPtr, ClonerPtr, &Session](sol::table, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
					if (!CurrentCloner)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_layout -> cloner unavailable"));
						return sol::lua_nil;
					}

					UCEClonerLayoutBase* ActiveLayout = FindOrCreateCurrentLayout(CurrentCloner);
					if (!ActiveLayout)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_layout -> no active/current layout"));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureClonerLayout", "NeoStack: Configure Cloner Layout"));
					return sol::make_object(InnerLua, ConfigureWorkflowObject(InnerLua, ActiveLayout, Params, ActorPtr.Get()));
				};

				Handle["configure_extension"] = [ActorPtr, ClonerPtr, &Session](sol::table, const std::string& ExtensionId, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
					if (!CurrentCloner)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_extension -> cloner unavailable"));
						return sol::lua_nil;
					}

					const FString Identifier = ToFString(ExtensionId);
					UCEClonerExtensionBase* Extension = FindOrCreateClonerExtension(CurrentCloner, Identifier);
					if (!Extension)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor:configure_extension -> extension '%s' unavailable"), *Identifier));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureClonerExtension", "NeoStack: Configure Cloner Extension"));
					return sol::make_object(InnerLua, ConfigureWorkflowObject(InnerLua, Extension, Params, ActorPtr.Get()));
				};

				Handle["refresh_attachments"] = [ActorPtr, ClonerPtr, &Session](sol::table, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
					AActor* CurrentActor = ActorPtr.Get();
					if (!CurrentActor || !CurrentCloner)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:refresh_attachments -> cloner unavailable"));
						return sol::lua_nil;
					}
	
						const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "RefreshClonerAttachments", "NeoStack: Refresh Cloner Attachments"));
						if (!ForceUpdateCloner(CurrentCloner, Session))
						{
							return sol::lua_nil;
						}
						CurrentActor->MarkPackageDirty();
						return sol::make_object(InnerLua, ClonerInfo(InnerLua, CurrentActor, CurrentCloner));
					};

					Handle["attach_source"] = [ActorPtr, ClonerPtr, &Session](sol::table, const std::string& SourceActorId, sol::this_state InnerState) -> sol::object
					{
						sol::state_view InnerLua(InnerState);
						UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
						AActor* CurrentActor = ActorPtr.Get();
						if (!CurrentActor || !CurrentCloner)
						{
							Session.Log(TEXT("[FAIL] cloner_effector_actor:attach_source -> cloner unavailable"));
							return sol::lua_nil;
						}

						UWorld* World = CurrentActor->GetWorld();
						AActor* SourceActor = NeoLuaActor::FindByNameOrLabel(World, ToFString(SourceActorId));
						if (!SourceActor)
						{
							Session.Log(TEXT("[FAIL] cloner_effector_actor:attach_source -> source actor not found"));
							return sol::lua_nil;
						}
						if (SourceActor == CurrentActor)
						{
							Session.Log(TEXT("[FAIL] cloner_effector_actor:attach_source -> source cannot be the cloner actor"));
							return sol::lua_nil;
						}

						const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "AttachClonerSource", "NeoStack: Attach Cloner Source"));
						CurrentActor->Modify();
						CurrentCloner->Modify();
						SourceActor->Modify();

						if (USceneComponent* SourceRoot = SourceActor->GetRootComponent())
						{
							SourceRoot->Modify();
							if (SourceRoot->Mobility == EComponentMobility::Static)
							{
								SourceRoot->SetMobility(EComponentMobility::Movable);
							}
						}

						const bool bAttached = SourceActor->AttachToActor(CurrentActor, FAttachmentTransformRules::KeepWorldTransform);
						if (!bAttached)
						{
							Session.Log(TEXT("[FAIL] cloner_effector_actor:attach_source -> AttachToActor failed"));
							return sol::lua_nil;
						}
						if (GEngine)
						{
							GEngine->BroadcastLevelActorAttached(SourceActor, CurrentActor);
						}
						if (!ForceUpdateCloner(CurrentCloner, Session))
						{
							return sol::lua_nil;
						}

						CurrentActor->MarkPackageDirty();
						SourceActor->MarkPackageDirty();
						sol::table Result = ClonerInfo(InnerLua, CurrentActor, CurrentCloner);
						Result["attached"] = true;
						Result["source_actor"] = TCHAR_TO_UTF8(*SourceActor->GetActorLabel());
						Result["source_name"] = TCHAR_TO_UTF8(*SourceActor->GetName());
						if (const USceneComponent* SourceRoot = SourceActor->GetRootComponent())
						{
							Result["source_mobility"] = TCHAR_TO_UTF8(*StaticEnum<EComponentMobility::Type>()->GetNameStringByValue(SourceRoot->Mobility));
						}
						return sol::make_object(InnerLua, Result);
					};

					Handle["convert"] = [ActorPtr, ClonerPtr, &Session](sol::table, const std::string& Mode, sol::this_state InnerState) -> sol::object
					{
						sol::state_view InnerLua(InnerState);
						UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
						AActor* CurrentActor = ActorPtr.Get();
						if (!CurrentActor || !CurrentCloner)
						{
							Session.Log(TEXT("[FAIL] cloner_effector_actor:convert -> cloner unavailable"));
							return sol::lua_nil;
						}

						const FString ModeString = ToFString(Mode);
						FName FunctionName;
						FString NormalizedMode;
						if (ModeString.Equals(TEXT("dynamic_mesh"), ESearchCase::IgnoreCase))
						{
							FunctionName = TEXT("ConvertToDynamicMesh");
							NormalizedMode = TEXT("dynamic_mesh");
						}
						else if (ModeString.Equals(TEXT("dynamic_meshes"), ESearchCase::IgnoreCase))
						{
							FunctionName = TEXT("ConvertToDynamicMeshes");
							NormalizedMode = TEXT("dynamic_meshes");
						}
						else if (ModeString.Equals(TEXT("static_mesh"), ESearchCase::IgnoreCase))
						{
							FunctionName = TEXT("ConvertToStaticMesh");
							NormalizedMode = TEXT("static_mesh");
						}
						else if (ModeString.Equals(TEXT("static_meshes"), ESearchCase::IgnoreCase))
						{
							FunctionName = TEXT("ConvertToStaticMeshes");
							NormalizedMode = TEXT("static_meshes");
						}
						else if (ModeString.Equals(TEXT("instanced_static_meshes"), ESearchCase::IgnoreCase))
						{
							FunctionName = TEXT("ConvertToInstancedStaticMeshes");
							NormalizedMode = TEXT("instanced_static_meshes");
						}
						else
						{
							Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor:convert -> unsupported mode '%s'"), *ModeString));
							return sol::lua_nil;
						}

						UFunction* ConvertFunction = CurrentCloner->FindFunction(FunctionName);
						if (!ConvertFunction)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor:convert(%s) -> %s function unavailable"), *NormalizedMode, *FunctionName.ToString()));
							return sol::lua_nil;
						}

						UWorld* World = CurrentActor->GetWorld();
						const TSet<AActor*> ExistingActors = CollectWorldActors(World);

						const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConvertClonerDynamicMesh", "NeoStack: Convert Cloner To Dynamic Mesh"));
						CurrentCloner->Modify();
						CurrentCloner->SetForceSolo(true);
						CurrentCloner->Activate(true);
						CurrentCloner->ReinitializeSystem();
						CurrentCloner->AdvanceSimulation(8, 1.0f / 30.0f);
						CurrentCloner->ProcessEvent(ConvertFunction, nullptr);

						TArray<AActor*> ConvertedActors;
						for (AActor* Candidate : CollectWorldActors(World))
						{
							if (!ExistingActors.Contains(Candidate))
							{
								ConvertedActors.Add(Candidate);
							}
						}

						sol::table Result = InnerLua.create_table();
						Result["mode"] = TCHAR_TO_UTF8(*NormalizedMode);
						Result["function"] = TCHAR_TO_UTF8(*FunctionName.ToString());
						Result["attempted"] = true;
						if (ConvertedActors.IsEmpty())
						{
							Session.Log(FString::Printf(TEXT("[WARN] cloner_effector_actor:convert(%s) -> conversion returned no actor"), *NormalizedMode));
							Result["success"] = false;
							Result["actor_count"] = 0;
							Result["reason"] = "no_output_actor_created";
							Result["headless_note"] = "UE ClonerEffector conversion depends on Niagara SimCache simulation data; under -nullrhi the engine logs 'SimCache Error: No valid simulation data' and creates no output actor.";
							Result["actors"] = InnerLua.create_table();
							return sol::make_object(InnerLua, Result);
						}

						CurrentActor->MarkPackageDirty();
						for (AActor* ConvertedActor : ConvertedActors)
						{
							ConvertedActor->MarkPackageDirty();
						}

						Result["success"] = true;
						Result["actor_count"] = ConvertedActors.Num();
						sol::table Actors = InnerLua.create_table();
						for (int32 Index = 0; Index < ConvertedActors.Num(); ++Index)
						{
							Actors[Index + 1] = ConvertedActorSummary(InnerLua, ConvertedActors[Index]);
						}
						Result["actors"] = Actors;
						Result["first_actor"] = Actors[1];
						return sol::make_object(InnerLua, Result);
					};
	
					Handle["configure_type"] = [ActorPtr, EffectorPtr, &Session](sol::table, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UCEEffectorComponent* CurrentEffector = EffectorPtr.Get();
					if (!CurrentEffector || !CurrentEffector->GetActiveType())
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_type -> active effector type unavailable"));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureEffectorType", "NeoStack: Configure Effector Type"));
					return sol::make_object(InnerLua, ConfigureWorkflowObject(InnerLua, CurrentEffector->GetActiveType(), Params, ActorPtr.Get()));
				};

				Handle["configure_mode"] = [ActorPtr, EffectorPtr, &Session](sol::table, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UCEEffectorComponent* CurrentEffector = EffectorPtr.Get();
					if (!CurrentEffector || !CurrentEffector->GetActiveMode())
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_mode -> active effector mode unavailable"));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureEffectorMode", "NeoStack: Configure Effector Mode"));
					return sol::make_object(InnerLua, ConfigureWorkflowObject(InnerLua, CurrentEffector->GetActiveMode(), Params, ActorPtr.Get()));
				};

				Handle["configure_effect"] = [ActorPtr, EffectorPtr, &Session](sol::table, const std::string& EffectId, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
					UCEEffectorComponent* CurrentEffector = EffectorPtr.Get();
					if (!CurrentEffector)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_effect -> effector unavailable"));
						return sol::lua_nil;
					}

					const FString Identifier = ToFString(EffectId);
					for (const TObjectPtr<UCEEffectorEffectBase>& Effect : CurrentEffector->GetActiveEffects())
					{
						if (MatchesEffectorExtension(Effect.Get(), Identifier))
						{
							const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "ConfigureEffectorEffect", "NeoStack: Configure Effector Effect"));
							return sol::make_object(InnerLua, ConfigureWorkflowObject(InnerLua, Effect.Get(), Params, ActorPtr.Get()));
						}
					}

					Session.Log(FString::Printf(TEXT("[FAIL] cloner_effector_actor:configure_effect -> effect '%s' unavailable"), *Identifier));
					return sol::lua_nil;
#else
					Session.Log(TEXT("[FAIL] cloner_effector_actor:configure_effect -> effector effects require Unreal Engine 5.6 or newer"));
					return sol::lua_nil;
#endif
				};

				Handle["link_effector"] = [ClonerPtr, &Session](sol::table, const std::string& EffectorActorId, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UWorld* World = GetEditorWorld();
					UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
					if (!World || !CurrentCloner)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:link_effector -> cloner unavailable"));
						return sol::lua_nil;
					}

					AActor* EffectorActor = NeoLuaActor::FindByNameOrLabel(World, ToFString(EffectorActorId));
					if (!EffectorActor || !FindEffector(EffectorActor))
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:link_effector -> effector actor not found"));
						return sol::lua_nil;
					}

					UCEClonerEffectorExtension* EffectorExtension = FindOrCreateEffectorExtension(CurrentCloner);
					if (!EffectorExtension)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:link_effector -> effector extension unavailable"));
						return sol::lua_nil;
					}

					EffectorExtension->Modify();
					if (!EffectorExtension->LinkEffector(EffectorActor))
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:link_effector -> LinkEffector failed"));
						return sol::lua_nil;
					}

					sol::table Result = InnerLua.create_table();
					Result["linked"] = EffectorExtension->IsEffectorLinked(EffectorActor);
					Result["linked_effector_count"] = EffectorExtension->GetEffectorCount();
					return sol::make_object(InnerLua, Result);
				};

				Handle["unlink_effector"] = [ClonerPtr, &Session](sol::table, const std::string& EffectorActorId, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UWorld* World = GetEditorWorld();
					UCEClonerComponent* CurrentCloner = ClonerPtr.Get();
					if (!World || !CurrentCloner)
					{
						Session.Log(TEXT("[FAIL] cloner_effector_actor:unlink_effector -> cloner unavailable"));
						return sol::lua_nil;
					}

					AActor* EffectorActor = NeoLuaActor::FindByNameOrLabel(World, ToFString(EffectorActorId));
					UCEClonerEffectorExtension* EffectorExtension = FindOrCreateEffectorExtension(CurrentCloner);
					if (!EffectorActor || !EffectorExtension)
					{
						return sol::lua_nil;
					}

					EffectorExtension->Modify();
					const bool bResult = EffectorExtension->UnlinkEffector(EffectorActor);
					sol::table Result = InnerLua.create_table();
					Result["unlinked"] = bResult && !EffectorExtension->IsEffectorLinked(EffectorActor);
					Result["linked_effector_count"] = EffectorExtension->GetEffectorCount();
					return sol::make_object(InnerLua, Result);
				};

				Session.Log(FString::Printf(TEXT("[OK] cloner_effector_actor(\"%s\")"), *ActorIdString));
				return sol::make_object(LuaView, Handle);
			});
	}
}

class FNSAI_ClonerEffectorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildClonerEffectorDescriptor());
		Registrar.RegisterLuaBinding(
			ClonerEffectorExtensionId,
			TEXT("ClonerEffector"),
			{
				{ TEXT("cloner_effector_actor(actor)"), TEXT("Open a Cloner or Effector level actor handle by label/name"), TEXT("handle or nil") },
				{ TEXT("handle:info()"), TEXT("Inspect component state, active layout/extensions, effects, and properties"), TEXT("table") },
				{ TEXT("handle:list(what)"), TEXT("List layouts, layout_classes, extension_classes, effector_types, effector_type_classes, effector_mode_classes, or effector_effect_classes"), TEXT("table[]") },
				{ TEXT("handle:configure(opts)"), TEXT("Configure cloner opts {enabled, seed, color, global_scale, global_rotation, layout_name} or effector opts {enabled, magnitude, color, type_name, mode_name}"), TEXT("info table or nil") },
					{ TEXT("handle:configure_layout(props)"), TEXT("Configure editable properties on the active cloner layout using native setter-aware property writes"), TEXT("layout summary or nil") },
					{ TEXT("handle:configure_extension(extension, props)"), TEXT("Configure editable properties on a cloner extension by extension/class name"), TEXT("extension summary or nil") },
					{ TEXT("handle:refresh_attachments()"), TEXT("Force the Cloner attachment tree to rebuild and return attachment/root actor state"), TEXT("info table or nil") },
					{ TEXT("handle:attach_source(actor)"), TEXT("Attach a level actor as a Cloner source, force refresh, and return attachment/root actor state"), TEXT("info table or nil") },
					{ TEXT("handle:convert(mode)"), TEXT("Convert a Cloner to output geometry. modes: 'dynamic_mesh', 'dynamic_meshes', 'static_mesh', 'static_meshes', 'instanced_static_meshes'"), TEXT("{mode, function, attempted, success, actor_count, actors[], reason?} or nil") },
					{ TEXT("handle:configure_type(props)"), TEXT("Configure editable properties on the active effector type using native setter-aware property writes"), TEXT("type summary or nil") },
				{ TEXT("handle:configure_mode(props)"), TEXT("Configure editable properties on the active effector mode using native setter-aware property writes"), TEXT("mode summary or nil") },
				{ TEXT("handle:configure_effect(effect, props)"), TEXT("Configure editable properties on an active effector effect by extension/class name"), TEXT("effect summary or nil") },
				{ TEXT("handle:link_effector(actor)"), TEXT("Link an Effector actor to a Cloner actor through the Cloner Effector extension"), TEXT("{linked, linked_effector_count} or nil") },
				{ TEXT("handle:unlink_effector(actor)"), TEXT("Unlink an Effector actor from a Cloner actor"), TEXT("{unlinked, linked_effector_count} or nil") },
			},
			FLuaBindingFunc::CreateStatic(&BindClonerEffectorLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(ClonerEffectorExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_ClonerEffectorModule, NSAI_ClonerEffector_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIClonerEffectorIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIClonerEffectorIntegrationUnavailableModule, NSAI_ClonerEffector_Integration)
#endif
