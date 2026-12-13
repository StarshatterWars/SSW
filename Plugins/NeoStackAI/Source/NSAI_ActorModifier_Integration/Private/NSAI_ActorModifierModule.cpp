#ifndef WITH_NSAI_ACTORMODIFIER_INTEGRATION
#define WITH_NSAI_ACTORMODIFIER_INTEGRATION 0
#endif
#if WITH_NSAI_ACTORMODIFIER_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyTable.h"

#include "Editor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Modifiers/ActorModifierAlignBetweenModifier.h"
#include "Modifiers/ActorModifierAutoFollowModifier.h"
#include "Modifiers/ActorModifierCoreBase.h"
#include "Modifiers/ActorModifierCoreStack.h"
#include "Modifiers/ActorModifierLookAtModifier.h"
#include "Modifiers/ActorModifierSplinePathModifier.h"
#include "Modifiers/Utilities/ActorModifierCoreLibrary.h"
#include "Modifiers/Utilities/ActorModifierCoreLibraryDefs.h"
#include "Subsystems/ActorModifierCoreSubsystem.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* ActorModifierExtensionId = TEXT("neostack.actor_modifier");

	FNeoStackExtensionDescriptor BuildActorModifierDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = ActorModifierExtensionId;
		Descriptor.DisplayName = TEXT("Actor Modifier");
		Descriptor.ModuleName = TEXT("NSAI_ActorModifier_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("motion-design");
		Descriptor.Description = TEXT("Author Motion Design actor modifier stacks from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("motion-design"), TEXT("actor-modifier") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	UActorModifierCoreBase* GetModifierAt(UActorModifierCoreStack* Stack, int32 OneBasedIndex)
	{
		TArray<UActorModifierCoreBase*> Modifiers;
		if (!Stack || !UActorModifierCoreLibrary::GetStackModifiers(Stack, Modifiers))
		{
			return nullptr;
		}

		const int32 ZeroBasedIndex = OneBasedIndex - 1;
		return Modifiers.IsValidIndex(ZeroBasedIndex) ? Modifiers[ZeroBasedIndex] : nullptr;
	}

	int32 GetModifierIndex(UActorModifierCoreStack* Stack, UActorModifierCoreBase* Modifier)
	{
		TArray<UActorModifierCoreBase*> Modifiers;
		if (!Stack || !Modifier || !UActorModifierCoreLibrary::GetStackModifiers(Stack, Modifiers))
		{
			return 0;
		}

		const int32 ZeroBasedIndex = Modifiers.IndexOfByKey(Modifier);
		return ZeroBasedIndex == INDEX_NONE ? 0 : ZeroBasedIndex + 1;
	}

	EActorModifierCoreStackPosition ReadStackPosition(const sol::table& OptsTable, const char* Key, const char* DefaultValue)
	{
		const std::string Position = OptsTable.get_or<std::string>(Key, DefaultValue);
		return FString(UTF8_TO_TCHAR(Position.c_str())).Equals(TEXT("before"), ESearchCase::IgnoreCase)
			? EActorModifierCoreStackPosition::Before
			: EActorModifierCoreStackPosition::After;
	}

	EActorModifierReferenceContainer ReadReferenceContainer(const sol::table& Params, const char* Key, EActorModifierReferenceContainer DefaultValue)
	{
		const std::string Value = Params.get_or<std::string>(Key, "");
		const FString Text = UTF8_TO_TCHAR(Value.c_str());
		if (Text.Equals(TEXT("previous"), ESearchCase::IgnoreCase))
		{
			return EActorModifierReferenceContainer::Previous;
		}
		if (Text.Equals(TEXT("next"), ESearchCase::IgnoreCase))
		{
			return EActorModifierReferenceContainer::Next;
		}
		if (Text.Equals(TEXT("first"), ESearchCase::IgnoreCase))
		{
			return EActorModifierReferenceContainer::First;
		}
		if (Text.Equals(TEXT("last"), ESearchCase::IgnoreCase))
		{
			return EActorModifierReferenceContainer::Last;
		}
		if (Text.Equals(TEXT("other"), ESearchCase::IgnoreCase))
		{
			return EActorModifierReferenceContainer::Other;
		}
		return DefaultValue;
	}

	FString ReferenceContainerToString(EActorModifierReferenceContainer Value)
	{
		switch (Value)
		{
		case EActorModifierReferenceContainer::Previous:
			return TEXT("Previous");
		case EActorModifierReferenceContainer::Next:
			return TEXT("Next");
		case EActorModifierReferenceContainer::First:
			return TEXT("First");
		case EActorModifierReferenceContainer::Last:
			return TEXT("Last");
		case EActorModifierReferenceContainer::Other:
		default:
			return TEXT("Other");
		}
	}

	AActor* ResolveActor(UWorld* World, const FString& ActorId)
	{
		if (!World || ActorId.IsEmpty())
		{
			return nullptr;
		}

		if (AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ActorId))
		{
			return Actor;
		}
		return FindObject<AActor>(nullptr, *ActorId);
	}

	sol::table ActorRefSummary(sol::state_view Lua, AActor* Actor)
	{
		sol::table Result = Lua.create_table();
		Result["valid"] = Actor != nullptr;
		Result["label"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		Result["name"] = Actor ? TCHAR_TO_UTF8(*Actor->GetName()) : "";
		Result["path"] = Actor ? TCHAR_TO_UTF8(*Actor->GetPathName()) : "";
		return Result;
	}

	template <typename NameRangeType>
	sol::table NameRangeToTable(sol::state_view Lua, const NameRangeType& Names, int32& OutCount)
	{
		sol::table Result = Lua.create_table();
		OutCount = 0;
		for (const FName& Name : Names)
		{
			Result[++OutCount] = TCHAR_TO_UTF8(*Name.ToString());
		}
		return Result;
	}

	sol::table SceneTreeActorSummary(sol::state_view Lua, const FActorModifierSceneTreeActor& ReferenceActor)
	{
		sol::table Result = ActorRefSummary(Lua, ReferenceActor.ReferenceActorWeak.Get());
		Result["container"] = TCHAR_TO_UTF8(*ReferenceContainerToString(ReferenceActor.ReferenceContainer));
		Result["skip_hidden"] = ReferenceActor.bSkipHiddenActors;
		return Result;
	}

	AActor* InvokeActorGetter(UActorModifierCoreBase* Modifier, const FName FunctionName)
	{
		if (!Modifier)
		{
			return nullptr;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function || Function->NumParms != 1 || Function->ParmsSize != sizeof(AActor*))
		{
			return nullptr;
		}

		FObjectProperty* ReturnProperty = CastField<FObjectProperty>(Function->GetReturnProperty());
		if (!ReturnProperty || !ReturnProperty->PropertyClass || !ReturnProperty->PropertyClass->IsChildOf(AActor::StaticClass()))
		{
			return nullptr;
		}

		struct FActorGetterParams
		{
			AActor* ReturnValue = nullptr;
		};

		FActorGetterParams Params;
		Modifier->ProcessEvent(Function, &Params);
		return Params.ReturnValue;
	}

	bool InvokeSceneTreeActorGetter(UActorModifierCoreBase* Modifier, const FName FunctionName, FActorModifierSceneTreeActor& OutReferenceActor)
	{
		if (!Modifier)
		{
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function || Function->NumParms != 1)
		{
			return false;
		}

		FStructProperty* ReturnProperty = CastField<FStructProperty>(Function->GetReturnProperty());
		if (!ReturnProperty || ReturnProperty->Struct != FActorModifierSceneTreeActor::StaticStruct())
		{
			return false;
		}

		struct FSceneTreeActorGetterParams
		{
			FActorModifierSceneTreeActor ReturnValue;
		};

		FSceneTreeActorGetterParams Params;
		Modifier->ProcessEvent(Function, &Params);
		OutReferenceActor = Params.ReturnValue;
		return true;
	}

	void AddSoftActorGetterSummaries(sol::state_view Lua, UActorModifierCoreBase* Modifier, sol::table& Result)
	{
		if (!Modifier)
		{
			return;
		}

		if (!Result["spline_actor"].valid() && Modifier->FindFunction(TEXT("GetSplineActor")))
		{
			Result["spline_actor"] = ActorRefSummary(Lua, InvokeActorGetter(Modifier, TEXT("GetSplineActor")));
		}
		if (!Result["source_actor"].valid() && Modifier->FindFunction(TEXT("GetSourceActor")))
		{
			Result["source_actor"] = ActorRefSummary(Lua, InvokeActorGetter(Modifier, TEXT("GetSourceActor")));
		}
		if (!Result["container_actor"].valid() && Modifier->FindFunction(TEXT("GetContainerActor")))
		{
			Result["container_actor"] = ActorRefSummary(Lua, InvokeActorGetter(Modifier, TEXT("GetContainerActor")));
		}
		if (!Result["camera_actor"].valid() && Modifier->FindFunction(TEXT("GetCameraActor")))
		{
			Result["camera_actor"] = ActorRefSummary(Lua, InvokeActorGetter(Modifier, TEXT("GetCameraActor")));
		}
		if (!Result["reference_actor"].valid())
		{
			FActorModifierSceneTreeActor ReferenceActor;
			if (InvokeSceneTreeActorGetter(Modifier, TEXT("GetReferenceActor"), ReferenceActor))
			{
				Result["reference_actor"] = SceneTreeActorSummary(Lua, ReferenceActor);
			}
		}
	}

	void AddTypedModifierSummary(sol::state_view Lua, UActorModifierCoreBase* Modifier, sol::table& Result)
	{
		if (const UActorModifierLookAtModifier* LookAt = Cast<UActorModifierLookAtModifier>(Modifier))
		{
			Result["reference_actor"] = SceneTreeActorSummary(Lua, LookAt->GetReferenceActor());
			return;
		}

		if (const UActorModifierAutoFollowModifier* AutoFollow = Cast<UActorModifierAutoFollowModifier>(Modifier))
		{
			Result["reference_actor"] = SceneTreeActorSummary(Lua, AutoFollow->GetReferenceActor());
			return;
		}

		if (const UActorModifierSplinePathModifier* SplinePath = Cast<UActorModifierSplinePathModifier>(Modifier))
		{
			Result["spline_actor"] = ActorRefSummary(Lua, SplinePath->GetSplineActor());
			return;
		}

		if (const UActorModifierAlignBetweenModifier* AlignBetween = Cast<UActorModifierAlignBetweenModifier>(Modifier))
		{
			sol::table References = Lua.create_table();
			int32 Count = 0;
			for (const FActorModifierAlignBetweenWeightedActor& WeightedActor : AlignBetween->GetReferenceActors())
			{
				sol::table Entry = ActorRefSummary(Lua, WeightedActor.ActorWeak.Get());
				Entry["weight"] = WeightedActor.Weight;
				Entry["enabled"] = WeightedActor.bEnabled;
				References[++Count] = Entry;
			}
			Result["reference_actor_count"] = Count;
			Result["reference_actors"] = References;
		}

		AddSoftActorGetterSummaries(Lua, Modifier, Result);
	}

	bool InvokeSetReferenceActor(UActorModifierCoreBase* Modifier, const FActorModifierSceneTreeActor& ReferenceActor, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(TEXT("SetReferenceActor"));
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no SetReferenceActor function"), *Modifier->GetClass()->GetName());
			return false;
		}

		struct FSetReferenceActorParams
		{
			FActorModifierSceneTreeActor InReferenceActor;
		};

		FSetReferenceActorParams Params;
		Params.InReferenceActor = ReferenceActor;
		Modifier->ProcessEvent(Function, &Params);
		return true;
	}

	bool InvokeSetSplineActor(UActorModifierCoreBase* Modifier, AActor* Actor, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(TEXT("SetSplineActor"));
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no SetSplineActor function"), *Modifier->GetClass()->GetName());
			return false;
		}

		struct FSetSplineActorParams
		{
			AActor* InActor = nullptr;
		};

		FSetSplineActorParams Params;
		Params.InActor = Actor;
		Modifier->ProcessEvent(Function, &Params);
		return true;
	}

	bool InvokeSetObjectParameter(UActorModifierCoreBase* Modifier, const FName FunctionName, UObject* Object, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no %s function"), *Modifier->GetClass()->GetName(), *FunctionName.ToString());
			return false;
		}

		FObjectProperty* ObjectParam = nullptr;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				ObjectParam = CastField<FObjectProperty>(Property);
				break;
			}
		}

		if (!ObjectParam || !ObjectParam->PropertyClass)
		{
			OutError = FString::Printf(TEXT("%s on '%s' does not take a UObject parameter"), *FunctionName.ToString(), *Modifier->GetClass()->GetName());
			return false;
		}

		if (Object && !Object->IsA(ObjectParam->PropertyClass))
		{
			OutError = FString::Printf(TEXT("object '%s' is not a %s"), *Object->GetPathName(), *ObjectParam->PropertyClass->GetName());
			return false;
		}

		struct FSetObjectParams
		{
			UObject* Object = nullptr;
		};

		FSetObjectParams Params;
		Params.Object = Object;
		Modifier->ProcessEvent(Function, &Params);
		return true;
	}

	bool InvokeSetFloatParameter(UActorModifierCoreBase* Modifier, const FName FunctionName, const float Value, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no %s function"), *Modifier->GetClass()->GetName(), *FunctionName.ToString());
			return false;
		}

		FNumericProperty* FloatParam = nullptr;
		int32 InputParamCount = 0;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				++InputParamCount;
				if (!FloatParam)
				{
					FloatParam = CastField<FNumericProperty>(Property);
				}
			}
		}

		if (InputParamCount != 1 || !FloatParam || !FloatParam->IsFloatingPoint())
		{
			OutError = FString::Printf(TEXT("%s on '%s' does not take exactly one floating-point parameter"), *FunctionName.ToString(), *Modifier->GetClass()->GetName());
			return false;
		}

		TArray<uint8> Params;
		Params.SetNumZeroed(Function->ParmsSize);
		FloatParam->SetFloatingPointPropertyValue(FloatParam->ContainerPtrToValuePtr<void>(Params.GetData()), Value);
		Modifier->ProcessEvent(Function, Params.GetData());
		return true;
	}

	bool InvokeSetIntParameter(UActorModifierCoreBase* Modifier, const FName FunctionName, const int64 Value, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no %s function"), *Modifier->GetClass()->GetName(), *FunctionName.ToString());
			return false;
		}

		FNumericProperty* IntParam = nullptr;
		int32 InputParamCount = 0;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				++InputParamCount;
				if (!IntParam)
				{
					IntParam = CastField<FNumericProperty>(Property);
				}
			}
		}

		if (InputParamCount != 1 || !IntParam || !IntParam->IsInteger())
		{
			OutError = FString::Printf(TEXT("%s on '%s' does not take exactly one integer parameter"), *FunctionName.ToString(), *Modifier->GetClass()->GetName());
			return false;
		}

		TArray<uint8> Params;
		Params.SetNumZeroed(Function->ParmsSize);
		IntParam->SetIntPropertyValue(IntParam->ContainerPtrToValuePtr<void>(Params.GetData()), Value);
		Modifier->ProcessEvent(Function, Params.GetData());
		return true;
	}

	bool InvokeSetBoolParameter(UActorModifierCoreBase* Modifier, const FName FunctionName, const bool bValue, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no %s function"), *Modifier->GetClass()->GetName(), *FunctionName.ToString());
			return false;
		}

		FBoolProperty* BoolParam = nullptr;
		int32 InputParamCount = 0;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				++InputParamCount;
				if (!BoolParam)
				{
					BoolParam = CastField<FBoolProperty>(Property);
				}
			}
		}

		if (InputParamCount != 1 || !BoolParam)
		{
			OutError = FString::Printf(TEXT("%s on '%s' does not take exactly one bool parameter"), *FunctionName.ToString(), *Modifier->GetClass()->GetName());
			return false;
		}

		TArray<uint8> Params;
		Params.SetNumZeroed(Function->ParmsSize);
		BoolParam->SetPropertyValue(BoolParam->ContainerPtrToValuePtr<void>(Params.GetData()), bValue);
		Modifier->ProcessEvent(Function, Params.GetData());
		return true;
	}

	bool InvokeSetStructParameter(UActorModifierCoreBase* Modifier, const FName FunctionName, const sol::table& Value, FString& OutError, TArray<FString>& OutWarnings)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(FunctionName);
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no %s function"), *Modifier->GetClass()->GetName(), *FunctionName.ToString());
			return false;
		}

		FStructProperty* StructParam = nullptr;
		int32 InputParamCount = 0;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				++InputParamCount;
				if (!StructParam)
				{
					StructParam = CastField<FStructProperty>(Property);
				}
			}
		}

		if (InputParamCount != 1 || !StructParam || !StructParam->Struct)
		{
			OutError = FString::Printf(TEXT("%s on '%s' does not take exactly one struct parameter"), *FunctionName.ToString(), *Modifier->GetClass()->GetName());
			return false;
		}

		FStructOnScope Params(Function);
		uint8* ParamsBuffer = Params.GetStructMemory();
		void* StructMem = StructParam->ContainerPtrToValuePtr<void>(ParamsBuffer);
		if (!NeoLuaProperty::ApplyTableToStruct(StructParam->Struct, StructMem, Modifier, Value, OutError, &OutWarnings))
		{
			if (OutError.IsEmpty() && !OutWarnings.IsEmpty())
			{
				OutError = FString::Join(OutWarnings, TEXT("; "));
			}
			return false;
		}

		Modifier->ProcessEvent(Function, ParamsBuffer);
		return true;
	}

	bool InvokeSetReferenceActors(UActorModifierCoreBase* Modifier, const TSet<FActorModifierAlignBetweenWeightedActor>& ReferenceActors, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(TEXT("SetReferenceActors"));
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no SetReferenceActors function"), *Modifier->GetClass()->GetName());
			return false;
		}

		struct FSetReferenceActorsParams
		{
			TSet<FActorModifierAlignBetweenWeightedActor> InReferenceActors;
		};

		FSetReferenceActorsParams Params;
		Params.InReferenceActors = ReferenceActors;
		Modifier->ProcessEvent(Function, &Params);
		return true;
	}

	FClassProperty* FindSetActiveToolClassParam(UFunction* Function)
	{
		if (!Function)
		{
			return nullptr;
		}

		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			FProperty* Property = *It;
			if (Property
				&& Property->HasAnyPropertyFlags(CPF_Parm)
				&& !Property->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				return CastField<FClassProperty>(Property);
			}
		}
		return nullptr;
	}

	UClass* ResolveClassByNameOrPath(const FString& NameOrPath)
	{
		if (NameOrPath.IsEmpty())
		{
			return nullptr;
		}

		if (UClass* LoadedClass = LoadObject<UClass>(nullptr, *NameOrPath))
		{
			return LoadedClass;
		}
		if (UClass* DirectClass = FindObject<UClass>(nullptr, *NameOrPath))
		{
			return DirectClass;
		}

		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Candidate = *It;
			if (!Candidate || Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				continue;
			}

			if (Candidate->GetName().Equals(NameOrPath, ESearchCase::IgnoreCase)
				|| Candidate->GetPathName().Equals(NameOrPath, ESearchCase::IgnoreCase))
			{
				return Candidate;
			}
		}

		return nullptr;
	}

	UObject* GetObjectPropertyValueByName(UObject* Object, const FName PropertyName)
	{
		if (!Object)
		{
			return nullptr;
		}

		FObjectPropertyBase* ObjectProperty = FindFProperty<FObjectPropertyBase>(Object->GetClass(), PropertyName);
		if (!ObjectProperty)
		{
			return nullptr;
		}

		return ObjectProperty->GetObjectPropertyValue(ObjectProperty->ContainerPtrToValuePtr<void>(Object));
	}

	UClass* GetClassPropertyValueByName(UObject* Object, const FName PropertyName)
	{
		if (!Object)
		{
			return nullptr;
		}

		FClassProperty* ClassProperty = FindFProperty<FClassProperty>(Object->GetClass(), PropertyName);
		if (!ClassProperty)
		{
			return nullptr;
		}

		return Cast<UClass>(ClassProperty->GetObjectPropertyValue(ClassProperty->ContainerPtrToValuePtr<void>(Object)));
	}

	bool InvokeSetActiveToolClass(UActorModifierCoreBase* Modifier, UClass* ToolClass, FString& OutError)
	{
		if (!Modifier)
		{
			OutError = TEXT("modifier is null");
			return false;
		}
		if (!ToolClass)
		{
			OutError = TEXT("tool class is null");
			return false;
		}

		UFunction* Function = Modifier->FindFunction(TEXT("SetActiveToolClass"));
		if (!Function)
		{
			OutError = FString::Printf(TEXT("modifier '%s' has no SetActiveToolClass function"), *Modifier->GetClass()->GetName());
			return false;
		}

		FClassProperty* ClassParam = FindSetActiveToolClassParam(Function);
		if (!ClassParam)
		{
			OutError = FString::Printf(TEXT("modifier '%s' SetActiveToolClass has no class parameter"), *Modifier->GetClass()->GetName());
			return false;
		}
		if (ClassParam->MetaClass && !ToolClass->IsChildOf(ClassParam->MetaClass))
		{
			OutError = FString::Printf(TEXT("tool class '%s' is not a child of '%s'"),
				*ToolClass->GetPathName(),
				*ClassParam->MetaClass->GetPathName());
			return false;
		}

		struct FSetActiveToolClassParams
		{
			UClass* InClass = nullptr;
		};

		FSetActiveToolClassParams Params;
		Params.InClass = ToolClass;
		Modifier->ProcessEvent(Function, &Params);
		return true;
	}

	void AddPatternModifierSummary(sol::state_view Lua, UActorModifierCoreBase* Modifier, sol::table& Result)
	{
		if (!Modifier || !Modifier->FindFunction(TEXT("SetActiveToolClass")))
		{
			return;
		}

		sol::table Pattern = Lua.create_table();
		if (UClass* ActiveToolClass = GetClassPropertyValueByName(Modifier, TEXT("ActiveToolClass")))
		{
			Pattern["active_tool_class"] = TCHAR_TO_UTF8(*ActiveToolClass->GetPathName());
			Pattern["active_tool_class_name"] = TCHAR_TO_UTF8(*ActiveToolClass->GetName());
		}
		else
		{
			Pattern["active_tool_class"] = "";
			Pattern["active_tool_class_name"] = "";
		}

		UObject* ActiveTool = GetObjectPropertyValueByName(Modifier, TEXT("ActiveTool"));
		Pattern["active_tool_valid"] = ActiveTool != nullptr;
		if (ActiveTool)
		{
			Pattern["active_tool_class_actual"] = TCHAR_TO_UTF8(*ActiveTool->GetClass()->GetPathName());
			Pattern["active_tool_class_actual_name"] = TCHAR_TO_UTF8(*ActiveTool->GetClass()->GetName());
			Pattern["active_tool_name"] = TCHAR_TO_UTF8(*ActiveTool->GetName());
			Pattern["active_tool_properties"] = NeoLuaProperty::ReadAsTable(ActiveTool, Lua);
		}
		else
		{
			Pattern["active_tool_class_actual"] = "";
			Pattern["active_tool_class_actual_name"] = "";
			Pattern["active_tool_name"] = "";
			Pattern["active_tool_properties"] = Lua.create_table();
		}

		Result["pattern"] = Pattern;
	}

	UClass* ResolveModifierClass(const FString& NameOrPath)
	{
		if (NameOrPath.IsEmpty())
		{
			return nullptr;
		}

		if (UClass* DirectClass = FindObject<UClass>(nullptr, *NameOrPath))
		{
			return DirectClass->IsChildOf(UActorModifierCoreBase::StaticClass()) ? DirectClass : nullptr;
		}

		TSubclassOf<UActorModifierCoreBase> NamedClass;
		if (UActorModifierCoreLibrary::GetModifierClass(FName(*NameOrPath), NamedClass))
		{
			return NamedClass.Get();
		}

		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Candidate = *It;
			if (!Candidate
				|| Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
				|| !Candidate->IsChildOf(UActorModifierCoreBase::StaticClass()))
			{
				continue;
			}

			if (Candidate->GetName().Equals(NameOrPath, ESearchCase::IgnoreCase)
				|| Candidate->GetPathName().Equals(NameOrPath, ESearchCase::IgnoreCase))
			{
				return Candidate;
			}
		}

		return nullptr;
	}

	sol::table ModifierSummary(sol::state_view Lua, UActorModifierCoreBase* Modifier, int32 Index)
	{
		sol::table Result = Lua.create_table();
		if (!Modifier)
		{
			return Result;
		}

		FName ModifierName;
		UActorModifierCoreLibrary::GetModifierName(Modifier, ModifierName);
		FName Category;
		UActorModifierCoreLibrary::GetModifierCategory(Modifier, Category);
		bool bEnabled = false;
		UActorModifierCoreLibrary::IsModifierEnabled(Modifier, bEnabled);

		Result["index"] = Index;
		Result["name"] = TCHAR_TO_UTF8(*ModifierName.ToString());
		Result["class"] = TCHAR_TO_UTF8(*Modifier->GetClass()->GetName());
		Result["path"] = TCHAR_TO_UTF8(*Modifier->GetPathName());
		Result["category"] = TCHAR_TO_UTF8(*Category.ToString());
		Result["enabled"] = bEnabled;
		Result["dirty"] = Modifier->IsModifierDirty();
		Result["idle"] = Modifier->IsModifierIdle();
		Result["profiling"] = Modifier->IsModifierProfiling();
		Result["properties"] = NeoLuaProperty::ReadAsTable(Modifier, Lua);

		sol::table ProfilerTable = Lua.create_table();
		if (const TSharedPtr<FActorModifierCoreProfiler> Profiler = Modifier->GetProfiler())
		{
			ProfilerTable["valid"] = true;
			ProfilerTable["type"] = TCHAR_TO_UTF8(*Profiler->GetProfilerType().ToString());
			ProfilerTable["tag"] = TCHAR_TO_UTF8(*Profiler->GetProfilerTag());
			ProfilerTable["execution_time_ms"] = Profiler->GetExecutionTime();
			ProfilerTable["average_execution_time_ms"] = Profiler->GetAverageExecutionTime();
			ProfilerTable["total_execution_time_ms"] = Profiler->GetTotalExecutionTime();
			ProfilerTable["frame_count_delta"] = static_cast<double>(Profiler->GetFrameCountDelta());
			ProfilerTable["frame_rate_delta"] = Profiler->GetFrameRateDelta();

			sol::table MainStats = Lua.create_table();
			int32 MainStatCount = 0;
			for (const FName& StatName : Profiler->GetMainProfilingStats())
			{
				MainStats[++MainStatCount] = TCHAR_TO_UTF8(*StatName.ToString());
			}
			ProfilerTable["main_stat_count"] = MainStatCount;
			ProfilerTable["main_stats"] = MainStats;
		}
		else
		{
			ProfilerTable["valid"] = false;
		}
		Result["profiler"] = ProfilerTable;
		AddTypedModifierSummary(Lua, Modifier, Result);
		AddPatternModifierSummary(Lua, Modifier, Result);
		return Result;
	}

	sol::table ClassSummary(sol::state_view Lua, UClass* ModifierClass, int32 Index)
	{
		sol::table Result = Lua.create_table();
		if (!ModifierClass)
		{
			return Result;
		}

		FName ModifierName;
		UActorModifierCoreLibrary::GetModifierNameByClass(ModifierClass, ModifierName);
		FName Category;
		UActorModifierCoreLibrary::GetModifierCategoryByClass(ModifierClass, Category);

		Result["index"] = Index;
		Result["name"] = TCHAR_TO_UTF8(*ModifierName.ToString());
		Result["class"] = TCHAR_TO_UTF8(*ModifierClass->GetName());
		Result["path"] = TCHAR_TO_UTF8(*ModifierClass->GetPathName());
		Result["category"] = TCHAR_TO_UTF8(*Category.ToString());

		if (const UActorModifierCoreSubsystem* ModifierSubsystem = UActorModifierCoreSubsystem::Get())
		{
			ModifierSubsystem->ProcessModifierMetadata(ModifierName, [&Result, Lua](const FActorModifierCoreMetadata& Metadata) mutable -> bool
			{
				Result["multiple_allowed"] = Metadata.IsMultipleAllowed();
				Result["tick_allowed"] = Metadata.IsTickAllowed();

				int32 DependencyCount = 0;
				Result["dependencies"] = NameRangeToTable(Lua, Metadata.GetDependencies(), DependencyCount);
				Result["dependency_count"] = DependencyCount;

				int32 DisallowedBeforeCount = 0;
				Result["disallowed_before"] = NameRangeToTable(Lua, Metadata.GetDisallowedBefore(), DisallowedBeforeCount);
				Result["disallowed_before_count"] = DisallowedBeforeCount;

				int32 DisallowedAfterCount = 0;
				Result["disallowed_after"] = NameRangeToTable(Lua, Metadata.GetDisallowedAfter(), DisallowedAfterCount);
				Result["disallowed_after_count"] = DisallowedAfterCount;
				return true;
			});
		}
		return Result;
	}

	sol::table StackInfo(sol::state_view Lua, AActor* Actor, UActorModifierCoreStack* Stack)
	{
		sol::table Result = Lua.create_table();
		Result["actor"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		Result["has_stack"] = Stack != nullptr;

		sol::table PrimitivesTable = Lua.create_table();
		int32 PrimitiveCount = 0;
		int32 HoldoutPrimitiveCount = 0;
		if (Actor)
		{
			TArray<UPrimitiveComponent*> PrimitiveComponents;
			Actor->GetComponents<UPrimitiveComponent>(PrimitiveComponents, true);
			for (UPrimitiveComponent* PrimitiveComponent : PrimitiveComponents)
			{
				if (!IsValid(PrimitiveComponent))
				{
					continue;
				}

				sol::table PrimitiveSummary = Lua.create_table();
					PrimitiveSummary["name"] = TCHAR_TO_UTF8(*PrimitiveComponent->GetName());
					PrimitiveSummary["class"] = TCHAR_TO_UTF8(*PrimitiveComponent->GetClass()->GetName());
					PrimitiveSummary["holdout"] = PrimitiveComponent->bHoldout != 0;
					PrimitivesTable[++PrimitiveCount] = PrimitiveSummary;
				if (PrimitiveComponent->bHoldout)
				{
					++HoldoutPrimitiveCount;
				}
			}
		}
		Result["primitive_count"] = PrimitiveCount;
		Result["holdout_primitive_count"] = HoldoutPrimitiveCount;
		Result["primitives"] = PrimitivesTable;

		sol::table ModifiersTable = Lua.create_table();
		int32 Count = 0;
		if (Stack)
		{
			TArray<UActorModifierCoreBase*> Modifiers;
			if (UActorModifierCoreLibrary::GetStackModifiers(Stack, Modifiers))
			{
				for (UActorModifierCoreBase* Modifier : Modifiers)
				{
					++Count;
					ModifiersTable[Count] = ModifierSummary(Lua, Modifier, Count);
				}
			}
		}

		Result["dirty"] = Stack ? Stack->IsModifierDirty() : false;
		Result["profiling"] = Stack ? Stack->IsModifierProfiling() : false;
		Result["modifier_count"] = Count;
		Result["modifiers"] = ModifiersTable;
		return Result;
	}

	void BindActorModifierLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("actor_modifier_stack",
			[&Session](const std::string& ActorId, sol::optional<sol::table> Opts, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				UWorld* World = GetEditorWorld();
				if (!World)
				{
					Session.Log(TEXT("[FAIL] actor_modifier_stack -> no editor world"));
					return sol::lua_nil;
				}

				const FString ActorIdString = UTF8_TO_TCHAR(ActorId.c_str());
				AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ActorIdString);
				if (!Actor)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack(\"%s\") -> actor not found"), *ActorIdString));
					return sol::lua_nil;
				}

				const bool bCreate = !Opts.has_value() || Opts->get_or("create", true);
				UActorModifierCoreStack* Stack = nullptr;
				if (!UActorModifierCoreLibrary::FindModifierStack(Actor, Stack, bCreate) || !Stack)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack(\"%s\") -> stack unavailable"), *ActorIdString));
					return sol::lua_nil;
				}

				TWeakObjectPtr<AActor> ActorPtr = Actor;
				TWeakObjectPtr<UActorModifierCoreStack> StackPtr = Stack;
				sol::table Handle = LuaView.create_table();
				Handle["actor"] = TCHAR_TO_UTF8(*Actor->GetActorLabel());

				Handle["info"] = [ActorPtr, StackPtr](sol::table, sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					return StackInfo(InnerLua, ActorPtr.Get(), StackPtr.Get());
				};

				Handle["list"] = [ActorPtr, StackPtr](sol::table, const std::string& What, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					const FString WhatString = UTF8_TO_TCHAR(What.c_str());

					if (WhatString.Equals(TEXT("modifiers"), ESearchCase::IgnoreCase))
					{
						sol::table Info = StackInfo(InnerLua, ActorPtr.Get(), StackPtr.Get());
						sol::object Modifiers = Info["modifiers"];
						return Modifiers;
					}

					if (WhatString.Equals(TEXT("categories"), ESearchCase::IgnoreCase))
					{
						sol::table Result = InnerLua.create_table();
						TSet<FName> Categories;
						if (UActorModifierCoreLibrary::GetModifierCategories(Categories))
						{
							int32 Index = 0;
							for (const FName& Category : Categories)
							{
								Result[++Index] = TCHAR_TO_UTF8(*Category.ToString());
							}
						}
						return sol::make_object(InnerLua, Result);
					}

					TSet<TSubclassOf<UActorModifierCoreBase>> Classes;
					const bool bSupported = WhatString.Equals(TEXT("supported"), ESearchCase::IgnoreCase);
					if (bSupported)
					{
						if (const UActorModifierCoreSubsystem* ModifierSubsystem = UActorModifierCoreSubsystem::Get())
						{
							TSet<FName> AllowedModifiers = ModifierSubsystem->GetAllowedModifiers(ActorPtr.Get());
#if WITH_EDITOR
							AllowedModifiers = AllowedModifiers.Difference(ModifierSubsystem->GetHiddenModifiers());
#endif
							for (const FName& ModifierName : AllowedModifiers)
							{
								if (TSubclassOf<UActorModifierCoreBase> ModifierClass = ModifierSubsystem->GetRegisteredModifierClass(ModifierName))
								{
									Classes.Add(ModifierClass);
								}
							}
						}
					}
					else
					{
						UActorModifierCoreLibrary::GetAvailableModifiers(Classes);
					}

					sol::table Result = InnerLua.create_table();
					int32 Index = 0;
					for (const TSubclassOf<UActorModifierCoreBase>& ModifierClass : Classes)
					{
						if (UClass* Class = ModifierClass.Get())
						{
							Result[++Index] = ClassSummary(InnerLua, Class, Index);
						}
					}
					return sol::make_object(InnerLua, Result);
				};

				Handle["list_category"] = [](sol::table, const std::string& CategoryName, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					TSet<TSubclassOf<UActorModifierCoreBase>> Classes;
					UActorModifierCoreLibrary::GetModifiersByCategory(FName(*FString(UTF8_TO_TCHAR(CategoryName.c_str()))), Classes);

					sol::table Result = InnerLua.create_table();
					int32 Index = 0;
					for (const TSubclassOf<UActorModifierCoreBase>& ModifierClass : Classes)
					{
						if (UClass* Class = ModifierClass.Get())
						{
							Result[++Index] = ClassSummary(InnerLua, Class, Index);
						}
					}
					return sol::make_object(InnerLua, Result);
				};

				Handle["add"] = [StackPtr, &Session](sol::table, const std::string& NameOrPath, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreStack* CurrentStack = StackPtr.Get();
					if (!CurrentStack)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:add -> stack no longer valid"));
						return sol::lua_nil;
					}

					UClass* ModifierClass = ResolveModifierClass(UTF8_TO_TCHAR(NameOrPath.c_str()));
					if (!ModifierClass)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:add(\"%s\") -> modifier class not found"), UTF8_TO_TCHAR(NameOrPath.c_str())));
						return sol::lua_nil;
					}

					FActorModifierCoreInsertOperation Operation;
					Operation.ModifierClass = ModifierClass;
					if (OptsTable.has_value())
					{
						const int32 ContextIndex = OptsTable->get_or("context_index", 0);
						Operation.InsertPositionContext = GetModifierAt(CurrentStack, ContextIndex);
						Operation.InsertPosition = ReadStackPosition(OptsTable.value(), "position", "after");
					}
					else
					{
						Operation.InsertPosition = EActorModifierCoreStackPosition::After;
					}

					UActorModifierCoreBase* NewModifier = nullptr;
					if (!UActorModifierCoreLibrary::InsertModifier(CurrentStack, Operation, NewModifier) || !NewModifier)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:add -> InsertModifier failed"));
						return sol::lua_nil;
					}

					TArray<UActorModifierCoreBase*> Modifiers;
					UActorModifierCoreLibrary::GetStackModifiers(CurrentStack, Modifiers);
					const int32 NewIndex = Modifiers.IndexOfByKey(NewModifier) + 1;
					return sol::make_object(InnerLua, ModifierSummary(InnerLua, NewModifier, NewIndex));
				};

				Handle["clone"] = [StackPtr, &Session](sol::table, int32 Index, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreStack* CurrentStack = StackPtr.Get();
					UActorModifierCoreBase* SourceModifier = GetModifierAt(CurrentStack, Index);
					if (!CurrentStack || !SourceModifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:clone(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					FActorModifierCoreCloneOperation Operation;
					Operation.CloneModifier = SourceModifier;
					if (OptsTable.has_value())
					{
						Operation.ClonePositionContext = GetModifierAt(CurrentStack, OptsTable->get_or("context_index", 0));
						Operation.ClonePosition = ReadStackPosition(OptsTable.value(), "position", "after");
					}
					else
					{
						Operation.ClonePosition = EActorModifierCoreStackPosition::After;
					}

					UActorModifierCoreBase* ClonedModifier = nullptr;
					if (!UActorModifierCoreLibrary::CloneModifier(CurrentStack, Operation, ClonedModifier) || !ClonedModifier)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:clone -> CloneModifier failed"));
						return sol::lua_nil;
					}

					return sol::make_object(InnerLua, ModifierSummary(InnerLua, ClonedModifier, GetModifierIndex(CurrentStack, ClonedModifier)));
				};

				Handle["clone_from"] = [ActorPtr, StackPtr, &Session](sol::table, const std::string& SourceActorId, int32 SourceIndex, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					AActor* TargetActor = ActorPtr.Get();
					UWorld* World = TargetActor ? TargetActor->GetWorld() : GetEditorWorld();
					UActorModifierCoreStack* TargetStack = StackPtr.Get();
					if (!World || !TargetStack)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:clone_from -> target stack no longer valid"));
						return sol::lua_nil;
					}

					AActor* SourceActor = ResolveActor(World, UTF8_TO_TCHAR(SourceActorId.c_str()));
					if (!SourceActor)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:clone_from(\"%s\", %d) -> source actor not found"), UTF8_TO_TCHAR(SourceActorId.c_str()), SourceIndex));
						return sol::lua_nil;
					}

					UActorModifierCoreStack* SourceStack = nullptr;
					if (!UActorModifierCoreLibrary::FindModifierStack(SourceActor, SourceStack, false) || !SourceStack)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:clone_from(\"%s\", %d) -> source stack unavailable"), UTF8_TO_TCHAR(SourceActorId.c_str()), SourceIndex));
						return sol::lua_nil;
					}

					UActorModifierCoreBase* SourceModifier = GetModifierAt(SourceStack, SourceIndex);
					if (!SourceModifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:clone_from(\"%s\", %d) -> source modifier not found"), UTF8_TO_TCHAR(SourceActorId.c_str()), SourceIndex));
						return sol::lua_nil;
					}

					FActorModifierCoreCloneOperation Operation;
					Operation.CloneModifier = SourceModifier;
					if (OptsTable.has_value())
					{
						Operation.ClonePositionContext = GetModifierAt(TargetStack, OptsTable->get_or("context_index", 0));
						Operation.ClonePosition = ReadStackPosition(OptsTable.value(), "position", "after");
					}
					else
					{
						Operation.ClonePosition = EActorModifierCoreStackPosition::After;
					}

					UActorModifierCoreBase* ClonedModifier = nullptr;
					if (!UActorModifierCoreLibrary::CloneModifier(TargetStack, Operation, ClonedModifier) || !ClonedModifier)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:clone_from -> CloneModifier failed"));
						return sol::lua_nil;
					}

					return sol::make_object(InnerLua, ModifierSummary(InnerLua, ClonedModifier, GetModifierIndex(TargetStack, ClonedModifier)));
				};

				Handle["move"] = [StackPtr, &Session](sol::table, int32 Index, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreStack* CurrentStack = StackPtr.Get();
					UActorModifierCoreBase* MoveModifier = GetModifierAt(CurrentStack, Index);
					if (!CurrentStack || !MoveModifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:move(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					FActorModifierCoreMoveOperation Operation;
					Operation.MoveModifier = MoveModifier;
					if (OptsTable.has_value())
					{
						Operation.MovePositionContext = GetModifierAt(CurrentStack, OptsTable->get_or("context_index", 0));
						Operation.MovePosition = ReadStackPosition(OptsTable.value(), "position", "after");
					}
					else
					{
						Operation.MovePosition = EActorModifierCoreStackPosition::Before;
					}

					if (!UActorModifierCoreLibrary::MoveModifier(CurrentStack, Operation))
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:move -> MoveModifier failed"));
						return sol::lua_nil;
					}

					return sol::make_object(InnerLua, ModifierSummary(InnerLua, MoveModifier, GetModifierIndex(CurrentStack, MoveModifier)));
				};

				Handle["configure"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
					if (!Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					if (sol::optional<bool> Enabled = Params.get<sol::optional<bool>>("enabled"))
					{
						if (!UActorModifierCoreLibrary::EnableModifier(Modifier, Enabled.value()))
						{
							Session.Log(TEXT("[FAIL] actor_modifier_stack:configure -> EnableModifier failed"));
							return sol::lua_nil;
						}
					}

					if (sol::optional<sol::table> Properties = Params.get<sol::optional<sol::table>>("properties"))
					{
						FString Error;
						TArray<FString> Warnings;
						if (!NeoLuaProperty::ApplyTable(Modifier, Properties.value(), Error, &Warnings))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure -> %s"), *Error));
							return sol::lua_nil;
						}
						if (!Warnings.IsEmpty())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure -> %s"), *FString::Join(Warnings, TEXT("; "))));
							return sol::lua_nil;
						}
					}

					Modifier->MarkModifierDirty();
					return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
				};

					Handle["configure_reference"] = [ActorPtr, StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
					{
						sol::state_view InnerLua(InnerState);
						AActor* LocalActor = ActorPtr.Get();
					UWorld* World = LocalActor ? LocalActor->GetWorld() : GetEditorWorld();
					UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
					if (!Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					if (sol::optional<std::string> ReferenceActorId = Params.get<sol::optional<std::string>>("reference_actor"))
					{
						AActor* ReferenceActor = ResolveActor(World, UTF8_TO_TCHAR(ReferenceActorId->c_str()));
						if (!ReferenceActor)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> reference actor '%s' not found"), UTF8_TO_TCHAR(ReferenceActorId->c_str())));
							return sol::lua_nil;
						}

						FActorModifierSceneTreeActor SceneTreeActor(ReferenceActor);
						SceneTreeActor.ReferenceContainer = ReadReferenceContainer(Params, "reference_container", EActorModifierReferenceContainer::Other);
						SceneTreeActor.bSkipHiddenActors = Params.get_or("skip_hidden", false);

						FString Error;
						if (!InvokeSetReferenceActor(Modifier, SceneTreeActor, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					if (sol::optional<std::string> SplineActorId = Params.get<sol::optional<std::string>>("spline_actor"))
					{
						AActor* SplineActor = ResolveActor(World, UTF8_TO_TCHAR(SplineActorId->c_str()));
						if (!SplineActor)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> spline actor '%s' not found"), UTF8_TO_TCHAR(SplineActorId->c_str())));
							return sol::lua_nil;
						}

						FString Error;
						if (!InvokeSetSplineActor(Modifier, SplineActor, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					if (sol::optional<std::string> ContainerActorId = Params.get<sol::optional<std::string>>("container_actor"))
					{
						AActor* ContainerActor = ResolveActor(World, UTF8_TO_TCHAR(ContainerActorId->c_str()));
						if (!ContainerActor)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> container actor '%s' not found"), UTF8_TO_TCHAR(ContainerActorId->c_str())));
							return sol::lua_nil;
						}

						FString Error;
						if (!InvokeSetObjectParameter(Modifier, TEXT("SetContainerActor"), ContainerActor, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					if (sol::optional<std::string> CameraActorId = Params.get<sol::optional<std::string>>("camera_actor"))
					{
						AActor* CameraActor = ResolveActor(World, UTF8_TO_TCHAR(CameraActorId->c_str()));
						if (!CameraActor)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> camera actor '%s' not found"), UTF8_TO_TCHAR(CameraActorId->c_str())));
							return sol::lua_nil;
						}

						FString Error;
						if (!InvokeSetObjectParameter(Modifier, TEXT("SetCameraActor"), CameraActor, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					if (sol::optional<sol::table> ReferenceActorRows = Params.get<sol::optional<sol::table>>("reference_actors"))
					{
						TSet<FActorModifierAlignBetweenWeightedActor> WeightedActors;
						sol::table Rows = ReferenceActorRows.value();
						for (int32 RowIndex = 1; Rows[RowIndex].valid(); ++RowIndex)
						{
							sol::object RowObject = Rows[RowIndex];
							if (!RowObject.is<sol::table>())
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> reference_actors[%d] must be a table"), RowIndex));
								return sol::lua_nil;
							}

							sol::table Row = RowObject.as<sol::table>();
							std::string ActorId = Row.get_or<std::string>("actor", "");
							AActor* ReferenceActor = ResolveActor(World, UTF8_TO_TCHAR(ActorId.c_str()));
							if (!ReferenceActor)
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> reference_actors[%d] actor '%s' not found"), RowIndex, UTF8_TO_TCHAR(ActorId.c_str())));
								return sol::lua_nil;
							}

							WeightedActors.Add(FActorModifierAlignBetweenWeightedActor(
								ReferenceActor,
								static_cast<float>(Row.get_or("weight", 0.0)),
								Row.get_or("enabled", true)));
						}

						FString Error;
						if (!InvokeSetReferenceActors(Modifier, WeightedActors, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_reference -> %s"), *Error));
							return sol::lua_nil;
						}
					}

						Modifier->MarkModifierDirty();
						return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
					};

					Handle["configure_asset_reference"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
					{
						sol::state_view InnerLua(InnerState);
						UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
						if (!Modifier)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_asset_reference(%d) -> modifier not found"), Index));
							return sol::lua_nil;
						}

						if (sol::optional<std::string> TexturePath = Params.get<sol::optional<std::string>>("texture"))
						{
							UObject* Texture = NeoLuaAsset::Resolve<UObject>(UTF8_TO_TCHAR(TexturePath->c_str()));
							if (!Texture)
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_asset_reference -> texture '%s' not found"), UTF8_TO_TCHAR(TexturePath->c_str())));
								return sol::lua_nil;
							}

							FString Error;
							if (!InvokeSetObjectParameter(Modifier, TEXT("SetTexture"), Texture, Error))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_asset_reference -> %s"), *Error));
								return sol::lua_nil;
							}
						}

						Modifier->MarkModifierDirty();
						return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
					};

						Handle["configure_float_setter"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
						{
						sol::state_view InnerLua(InnerState);
						UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
						if (!Modifier)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_float_setter(%d) -> modifier not found"), Index));
							return sol::lua_nil;
						}

						const std::string FunctionNameString = Params.get_or<std::string>("function", "");
						if (FunctionNameString.empty())
						{
							Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_float_setter -> function is required"));
							return sol::lua_nil;
						}

						const float Value = static_cast<float>(Params.get_or("value", 0.0));
						FString Error;
						if (!InvokeSetFloatParameter(Modifier, FName(UTF8_TO_TCHAR(FunctionNameString.c_str())), Value, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_float_setter -> %s"), *Error));
							return sol::lua_nil;
						}

						Modifier->MarkModifierDirty();
							return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
						};

						Handle["configure_int_setter"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
						{
							sol::state_view InnerLua(InnerState);
							UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
							if (!Modifier)
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_int_setter(%d) -> modifier not found"), Index));
								return sol::lua_nil;
							}

							const std::string FunctionNameString = Params.get_or<std::string>("function", "");
							if (FunctionNameString.empty())
							{
								Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_int_setter -> function is required"));
								return sol::lua_nil;
							}

							const int64 Value = static_cast<int64>(Params.get_or("value", 0));
							FString Error;
							if (!InvokeSetIntParameter(Modifier, FName(UTF8_TO_TCHAR(FunctionNameString.c_str())), Value, Error))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_int_setter -> %s"), *Error));
								return sol::lua_nil;
							}

							Modifier->MarkModifierDirty();
							return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
						};

						Handle["configure_bool_setter"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
						{
							sol::state_view InnerLua(InnerState);
							UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
							if (!Modifier)
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_bool_setter(%d) -> modifier not found"), Index));
								return sol::lua_nil;
							}

							const std::string FunctionNameString = Params.get_or<std::string>("function", "");
							if (FunctionNameString.empty())
							{
								Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_bool_setter -> function is required"));
								return sol::lua_nil;
							}

							const bool bValue = Params.get_or("value", false);
							FString Error;
							if (!InvokeSetBoolParameter(Modifier, FName(UTF8_TO_TCHAR(FunctionNameString.c_str())), bValue, Error))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_bool_setter -> %s"), *Error));
								return sol::lua_nil;
							}

							Modifier->MarkModifierDirty();
							return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
						};

						Handle["configure_struct_setter"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
						{
						sol::state_view InnerLua(InnerState);
						UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
						if (!Modifier)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_struct_setter(%d) -> modifier not found"), Index));
							return sol::lua_nil;
						}

						const std::string FunctionNameString = Params.get_or<std::string>("function", "");
						if (FunctionNameString.empty())
						{
							Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_struct_setter -> function is required"));
							return sol::lua_nil;
						}

						sol::object ValueObj = Params["value"];
						if (!ValueObj.valid() || ValueObj == sol::lua_nil || !ValueObj.is<sol::table>())
						{
							Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_struct_setter -> value table is required"));
							return sol::lua_nil;
						}

						FString Error;
						TArray<FString> Warnings;
						if (!InvokeSetStructParameter(Modifier, FName(UTF8_TO_TCHAR(FunctionNameString.c_str())), ValueObj.as<sol::table>(), Error, Warnings))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_struct_setter -> %s"), *Error));
							return sol::lua_nil;
						}
						if (!Warnings.IsEmpty())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_struct_setter -> %s"), *FString::Join(Warnings, TEXT("; "))));
							return sol::lua_nil;
						}

						Modifier->MarkModifierDirty();
						return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
					};

					Handle["configure_pattern"] = [StackPtr, &Session](sol::table, int32 Index, sol::table Params, sol::this_state InnerState) -> sol::object
					{
						sol::state_view InnerLua(InnerState);
						UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
					if (!Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					if (!Modifier->FindFunction(TEXT("SetActiveToolClass")))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> modifier '%s' is not a pattern-style modifier"), *Modifier->GetClass()->GetName()));
						return sol::lua_nil;
					}

					if (sol::optional<std::string> ToolClassName = Params.get<sol::optional<std::string>>("tool_class"))
					{
						UClass* ToolClass = ResolveClassByNameOrPath(UTF8_TO_TCHAR(ToolClassName->c_str()));
						if (!ToolClass)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> tool class '%s' not found"), UTF8_TO_TCHAR(ToolClassName->c_str())));
							return sol::lua_nil;
						}

						FString Error;
						if (!InvokeSetActiveToolClass(Modifier, ToolClass, Error))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> %s"), *Error));
							return sol::lua_nil;
						}
					}

					UObject* ActiveTool = GetObjectPropertyValueByName(Modifier, TEXT("ActiveTool"));
					if (!ActiveTool)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> ActiveTool is invalid after tool selection"));
						return sol::lua_nil;
					}

					if (sol::optional<sol::table> ToolProperties = Params.get<sol::optional<sol::table>>("tool_properties"))
					{
						FString Error;
						TArray<FString> Warnings;
						if (!NeoLuaProperty::ApplyTable(ActiveTool, ToolProperties.value(), Error, &Warnings))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> %s"), *Error));
							return sol::lua_nil;
						}
						if (!Warnings.IsEmpty())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:configure_pattern -> %s"), *FString::Join(Warnings, TEXT("; "))));
							return sol::lua_nil;
						}
					}

					Modifier->MarkModifierDirty();
					return sol::make_object(InnerLua, ModifierSummary(InnerLua, Modifier, Index));
				};

				Handle["dependents"] = [StackPtr, &Session](sol::table, int32 Index, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
					if (!Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:dependents(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					TSet<UActorModifierCoreBase*> DependentModifiers;
					if (!UActorModifierCoreLibrary::GetDependentModifiers(Modifier, DependentModifiers))
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:dependents -> GetDependentModifiers failed"));
						return sol::lua_nil;
					}

					sol::table Result = InnerLua.create_table();
					int32 DependentIndex = 0;
					for (UActorModifierCoreBase* DependentModifier : DependentModifiers)
					{
						Result[++DependentIndex] = ModifierSummary(InnerLua, DependentModifier, GetModifierIndex(StackPtr.Get(), DependentModifier));
					}
					return sol::make_object(InnerLua, Result);
				};

				Handle["required"] = [StackPtr, &Session](sol::table, int32 Index, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreBase* Modifier = GetModifierAt(StackPtr.Get(), Index);
					if (!Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:required(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					TSet<UActorModifierCoreBase*> RequiredModifiers;
					if (!UActorModifierCoreLibrary::GetRequiredModifiers(Modifier, RequiredModifiers))
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:required -> GetRequiredModifiers failed"));
						return sol::lua_nil;
					}

					sol::table Result = InnerLua.create_table();
					int32 RequiredIndex = 0;
					for (UActorModifierCoreBase* RequiredModifier : RequiredModifiers)
					{
						Result[++RequiredIndex] = ModifierSummary(InnerLua, RequiredModifier, GetModifierIndex(StackPtr.Get(), RequiredModifier));
					}
					return sol::make_object(InnerLua, Result);
				};

				Handle["profile"] = [ActorPtr, StackPtr, &Session](sol::table, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreStack* CurrentStack = StackPtr.Get();
					if (!CurrentStack)
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:profile -> stack no longer valid"));
						return sol::lua_nil;
					}

					if (OptsTable.has_value())
					{
						if (sol::optional<bool> Enabled = OptsTable->get<sol::optional<bool>>("enabled"))
						{
							CurrentStack->SetModifierProfiling(Enabled.value());
						}
					}

					return sol::make_object(InnerLua, StackInfo(InnerLua, ActorPtr.Get(), CurrentStack));
				};

				Handle["remove"] = [StackPtr, &Session](sol::table, int32 Index, sol::optional<sol::table> OptsTable, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UActorModifierCoreStack* CurrentStack = StackPtr.Get();
					UActorModifierCoreBase* Modifier = GetModifierAt(CurrentStack, Index);
					if (!CurrentStack || !Modifier)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] actor_modifier_stack:remove(%d) -> modifier not found"), Index));
						return sol::lua_nil;
					}

					FActorModifierCoreRemoveOperation Operation;
					Operation.RemoveModifier = Modifier;
					Operation.bRemoveDependencies = OptsTable.has_value() && OptsTable->get_or("remove_dependencies", false);
					if (!UActorModifierCoreLibrary::RemoveModifier(CurrentStack, Operation))
					{
						Session.Log(TEXT("[FAIL] actor_modifier_stack:remove -> RemoveModifier failed"));
						return sol::lua_nil;
					}
					return sol::make_object(InnerLua, true);
				};

				Session.Log(FString::Printf(TEXT("[OK] actor_modifier_stack(\"%s\")"), *ActorIdString));
				return sol::make_object(LuaView, Handle);
			});
	}
}

class FNSAI_ActorModifierModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildActorModifierDescriptor());
		Registrar.RegisterLuaBinding(
			ActorModifierExtensionId,
			TEXT("ActorModifier"),
			{
				{ TEXT("actor_modifier_stack(actor, opts?)"), TEXT("Open/create a Motion Design Actor Modifier stack for a level actor. opts: {create=true}"), TEXT("stack handle or nil") },
				{ TEXT("stack:info()"), TEXT("Inspect stack and modifier state"), TEXT("{actor, has_stack, modifier_count, modifiers[]} table") },
				{ TEXT("stack:list(what)"), TEXT("List 'modifiers', 'categories', 'available', or 'supported' modifier classes"), TEXT("table[]") },
				{ TEXT("stack:list_category(category)"), TEXT("List modifier classes returned by UActorModifierCoreLibrary::GetModifiersByCategory"), TEXT("table[]") },
				{ TEXT("stack:add(name_or_class, opts?)"), TEXT("Insert a modifier by registered name or class path. opts: {position='after'|'before', context_index?}"), TEXT("modifier table or nil") },
				{ TEXT("stack:clone(index, opts?)"), TEXT("Clone a modifier. opts: {position='after'|'before', context_index?}"), TEXT("modifier table or nil") },
				{ TEXT("stack:clone_from(source_actor, source_index, opts?)"), TEXT("Clone a modifier from another actor stack into this stack. opts: {position='after'|'before', context_index?}"), TEXT("modifier table or nil") },
					{ TEXT("stack:move(index, opts?)"), TEXT("Move a modifier. opts: {position='after'|'before', context_index?}"), TEXT("modifier table or nil") },
					{ TEXT("stack:configure(index, opts)"), TEXT("Configure a modifier. opts: {enabled?, properties?}; property warnings fail instead of being ignored"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_reference(index, opts)"), TEXT("Configure actor-reference modifier fields. opts: {reference_actor?, spline_actor?, container_actor?, camera_actor?, reference_actors?}"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_asset_reference(index, opts)"), TEXT("Configure setter-backed asset references. opts: {texture?}; uses the modifier's SetTexture(UTexture*) when available"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_float_setter(index, opts)"), TEXT("Call a reflected single-float modifier setter. opts: {function, value}; use when direct property writes would bypass setter invariants"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_int_setter(index, opts)"), TEXT("Call a reflected single-integer modifier setter. opts: {function, value}; use when direct property writes would bypass setter invariants"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_bool_setter(index, opts)"), TEXT("Call a reflected single-bool modifier setter. opts: {function, value}; use when direct property writes would bypass setter invariants"), TEXT("modifier table or nil") },
						{ TEXT("stack:configure_struct_setter(index, opts)"), TEXT("Call a reflected single-struct modifier setter. opts: {function, value={...}}; value is applied through generic USTRUCT reflection"), TEXT("modifier table or nil") },
					{ TEXT("stack:configure_pattern(index, opts)"), TEXT("Configure Pattern-style active tool state. opts: {tool_class?, tool_properties?}; uses SetActiveToolClass then writes the active tool object"), TEXT("modifier table or nil") },
				{ TEXT("stack:dependents(index)"), TEXT("List stack modifiers that depend on the modifier at index"), TEXT("table[] or nil") },
				{ TEXT("stack:required(index)"), TEXT("List stack modifiers required by the modifier at index"), TEXT("table[] or nil") },
				{ TEXT("stack:profile(opts?)"), TEXT("Inspect or toggle stack profiling. opts: {enabled?}; profiler stats are exposed on modifier summaries"), TEXT("stack info table or nil") },
				{ TEXT("stack:remove(index, opts?)"), TEXT("Remove a modifier. opts: {remove_dependencies=false}"), TEXT("true or nil") },
			},
			FLuaBindingFunc::CreateStatic(&BindActorModifierLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(ActorModifierExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_ActorModifierModule, NSAI_ActorModifier_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIActorModifierIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIActorModifierIntegrationUnavailableModule, NSAI_ActorModifier_Integration)
#endif
