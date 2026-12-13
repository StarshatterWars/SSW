#ifndef WITH_NSAI_SMARTOBJECTS_INTEGRATION
#define WITH_NSAI_SMARTOBJECTS_INTEGRATION 0
#endif
#if WITH_NSAI_SMARTOBJECTS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"
#include "ScopedTransaction.h"

#include "SmartObjectDefinition.h"
#include "SmartObjectTypes.h"
#include "WorldConditionQuery.h"
#include "WorldConditionBase.h"
#include "WorldConditions/SmartObjectWorldConditionBase.h"
#include "WorldConditions/SmartObjectWorldConditionSchema.h"
#include "WorldConditions/WorldCondition_SmartObjectActorTagQuery.h"
#include "WorldConditions/SmartObjectWorldConditionObjectTagQuery.h"
#include "WorldConditions/SmartObjectWorldConditionSlotTagQuery.h"
#include "Logging/TokenizedMessage.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// HELPERS
// ============================================================================

static const char* TagMergingPolicyToString(ESmartObjectTagMergingPolicy Policy)
{
	switch (Policy)
	{
	case ESmartObjectTagMergingPolicy::Combine:  return "Combine";
	case ESmartObjectTagMergingPolicy::Override:  return "Override";
	default:                                      return "Combine";
	}
}

static bool ParseTagMergingPolicy(const FString& Str, ESmartObjectTagMergingPolicy& OutPolicy)
{
	if (Str.Equals(TEXT("Combine"), ESearchCase::IgnoreCase))  { OutPolicy = ESmartObjectTagMergingPolicy::Combine;  return true; }
	if (Str.Equals(TEXT("Override"), ESearchCase::IgnoreCase)) { OutPolicy = ESmartObjectTagMergingPolicy::Override; return true; }
	return false;
}

static const char* TagFilteringPolicyToString(ESmartObjectTagFilteringPolicy Policy)
{
	switch (Policy)
	{
	case ESmartObjectTagFilteringPolicy::NoFilter: return "NoFilter";
	case ESmartObjectTagFilteringPolicy::Combine:  return "Combine";
	case ESmartObjectTagFilteringPolicy::Override:  return "Override";
	default:                                        return "NoFilter";
	}
}

static bool ParseTagFilteringPolicy(const FString& Str, ESmartObjectTagFilteringPolicy& OutPolicy)
{
	if (Str.Equals(TEXT("NoFilter"), ESearchCase::IgnoreCase)) { OutPolicy = ESmartObjectTagFilteringPolicy::NoFilter; return true; }
	if (Str.Equals(TEXT("Combine"), ESearchCase::IgnoreCase))  { OutPolicy = ESmartObjectTagFilteringPolicy::Combine;  return true; }
	if (Str.Equals(TEXT("Override"), ESearchCase::IgnoreCase)) { OutPolicy = ESmartObjectTagFilteringPolicy::Override; return true; }
	return false;
}

static FGameplayTagContainer ParseTagContainer(sol::object TagsObj)
{
	FGameplayTagContainer Container;
	if (TagsObj.is<std::string>())
	{
		FString TagStr = NeoLuaStr::ToFString(TagsObj.as<std::string>());
		TArray<FString> TagStrings;
		TagStr.ParseIntoArray(TagStrings, TEXT(","));
		for (const FString& S : TagStrings)
		{
			FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*S.TrimStartAndEnd()), false);
			if (Tag.IsValid())
			{
				Container.AddTag(Tag);
			}
		}
	}
	else if (TagsObj.is<sol::table>())
	{
		sol::table TagArr = TagsObj.as<sol::table>();
		for (auto& KV : TagArr)
		{
			if (KV.second.is<std::string>())
			{
				FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(NeoLuaStr::ToFString(KV.second.as<std::string>())), false);
				if (Tag.IsValid())
				{
					Container.AddTag(Tag);
				}
			}
		}
	}
	return Container;
}

static sol::table TagContainerToLua(sol::state_view& Lua, const FGameplayTagContainer& Container)
{
	sol::table Arr = Lua.create_table();
	int Idx = 1;
	for (const FGameplayTag& Tag : Container)
	{
		Arr[Idx++] = TCHAR_TO_UTF8(*Tag.ToString());
	}
	return Arr;
}

static FString NormalizeObjectPathForLoad(FString Path)
{
	Path.TrimStartAndEndInline();
	if (Path.IsEmpty())
	{
		return Path;
	}

	const int32 LastSlash = Path.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const int32 LastDot = Path.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	if (LastSlash != INDEX_NONE && (LastDot == INDEX_NONE || LastDot < LastSlash))
	{
		Path += TEXT(".");
		Path += Path.Mid(LastSlash + 1);
	}
	return Path;
}

static UObject* LoadObjectByLuaPath(const FString& InPath)
{
	const FString ObjectPath = NormalizeObjectPathForLoad(InPath);
	UObject* Object = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath);
	if (!Object && !ObjectPath.Equals(InPath, ESearchCase::CaseSensitive))
	{
		Object = StaticLoadObject(UObject::StaticClass(), nullptr, *InPath);
	}
	return Object;
}

static UClass* ResolveClassByLuaName(const FString& ClassName)
{
	if (ClassName.IsEmpty())
	{
		return nullptr;
	}

	UClass* Class = FindObject<UClass>(nullptr, *ClassName);
	if (!Class)
	{
		Class = LoadObject<UClass>(nullptr, *ClassName);
	}
	if (!Class)
	{
		Class = StaticLoadClass(UObject::StaticClass(), nullptr, *ClassName);
	}

	if (!Class && !ClassName.Contains(TEXT("/")) && !ClassName.Contains(TEXT(".")))
	{
		const FString WithoutUPrefix = ClassName.StartsWith(TEXT("U")) ? ClassName.RightChop(1) : ClassName;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Candidate = *It;
			if (!Candidate || Candidate->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated))
			{
				continue;
			}

			const FString CandidateName = Candidate->GetName();
			const FString CandidateWithoutUPrefix = CandidateName.StartsWith(TEXT("U")) ? CandidateName.RightChop(1) : CandidateName;
			if (CandidateName.Equals(ClassName, ESearchCase::IgnoreCase) ||
				CandidateWithoutUPrefix.Equals(ClassName, ESearchCase::IgnoreCase) ||
				CandidateName.Equals(WithoutUPrefix, ESearchCase::IgnoreCase))
			{
				Class = Candidate;
				break;
			}
		}
	}

	return Class;
}

static UObject* InvokeObjectReturnFunction(UObject* Target, const TCHAR* FunctionName)
{
	if (!Target)
	{
		return nullptr;
	}

	UFunction* Function = Target->FindFunction(FunctionName);
	if (!Function)
	{
		return nullptr;
	}

	FObjectPropertyBase* ReturnProperty = nullptr;
	for (TFieldIterator<FProperty> It(Function); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_ReturnParm))
		{
			ReturnProperty = CastField<FObjectPropertyBase>(*It);
			break;
		}
	}
	if (!ReturnProperty)
	{
		return nullptr;
	}

	TArray<uint8> Params;
	Params.SetNumZeroed(Function->ParmsSize);
	Target->ProcessEvent(Function, Params.GetData());
	return ReturnProperty->GetObjectPropertyValue(ReturnProperty->ContainerPtrToValuePtr<void>(Params.GetData()));
}

static bool InvokeSingleObjectArgFunction(UObject* Target, const TCHAR* FunctionName, UObject* Argument, FString& OutError)
{
	if (!Target)
	{
		OutError = TEXT("target object is invalid");
		return false;
	}

	UFunction* Function = Target->FindFunction(FunctionName);
	if (!Function)
	{
		OutError = FString::Printf(TEXT("%s does not expose %s"), *Target->GetClass()->GetName(), FunctionName);
		return false;
	}

	FObjectPropertyBase* ArgProperty = nullptr;
	for (TFieldIterator<FProperty> It(Function); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Parm) && !It->HasAnyPropertyFlags(CPF_ReturnParm))
		{
			ArgProperty = CastField<FObjectPropertyBase>(*It);
			break;
		}
	}
	if (!ArgProperty)
	{
		OutError = FString::Printf(TEXT("%s has no object parameter"), FunctionName);
		return false;
	}
	if (Argument && ArgProperty->PropertyClass && !Argument->IsA(ArgProperty->PropertyClass))
	{
		OutError = FString::Printf(TEXT("%s expects %s but got %s"),
			FunctionName,
			*ArgProperty->PropertyClass->GetName(),
			*Argument->GetClass()->GetName());
		return false;
	}

	TArray<uint8> Params;
	Params.SetNumZeroed(Function->ParmsSize);
	ArgProperty->SetObjectPropertyValue(ArgProperty->ContainerPtrToValuePtr<void>(Params.GetData()), Argument);
	Target->ProcessEvent(Function, Params.GetData());
	return true;
}

static UObject* ReadObjectProperty(UObject* Owner, const TCHAR* PropertyName);

static sol::table BehaviorConfigToLua(sol::state_view& Lua, UObject* Config)
{
	sol::table Result = Lua.create_table();
	if (!Config)
	{
		return Result;
	}

	Result["class"] = TCHAR_TO_UTF8(*Config->GetClass()->GetName());
	Result["class_path"] = TCHAR_TO_UTF8(*Config->GetClass()->GetPathName());
	Result["path"] = TCHAR_TO_UTF8(*Config->GetPathName());
	Result["properties"] = NeoLuaProperty::ReadAsTable(Config, Lua);

	if (FClassProperty* BehaviorClassProp = CastField<FClassProperty>(Config->GetClass()->FindPropertyByName(TEXT("BehaviorClass"))))
	{
		if (UClass* BehaviorClass = Cast<UClass>(BehaviorClassProp->GetObjectPropertyValue_InContainer(Config)))
		{
			Result["behavior_class"] = TCHAR_TO_UTF8(*BehaviorClass->GetName());
			Result["behavior_class_path"] = TCHAR_TO_UTF8(*BehaviorClass->GetPathName());
		}
	}
	if (UObject* BehaviorTree = InvokeObjectReturnFunction(Config, TEXT("GetBehaviorTree")))
	{
		Result["behavior_tree_path"] = TCHAR_TO_UTF8(*BehaviorTree->GetPathName());
	}
	else if (FSoftObjectProperty* BehaviorTreeProp = CastField<FSoftObjectProperty>(Config->GetClass()->FindPropertyByName(TEXT("BehaviorTree"))))
	{
		const FSoftObjectPtr BehaviorTreePtr = BehaviorTreeProp->GetPropertyValue_InContainer(Config);
		if (!BehaviorTreePtr.IsNull())
		{
			Result["behavior_tree_path"] = TCHAR_TO_UTF8(*BehaviorTreePtr.ToSoftObjectPath().ToString());
		}
	}
	else if (UObject* BehaviorTreeObject = ReadObjectProperty(Config, TEXT("BehaviorTree")))
	{
		Result["behavior_tree_path"] = TCHAR_TO_UTF8(*BehaviorTreeObject->GetPathName());
	}
	if (FSoftObjectProperty* AnimMontageProp = CastField<FSoftObjectProperty>(Config->GetClass()->FindPropertyByName(TEXT("AnimMontage"))))
	{
		const FSoftObjectPtr AnimMontagePtr = AnimMontageProp->GetPropertyValue_InContainer(Config);
		if (!AnimMontagePtr.IsNull())
		{
			Result["anim_montage_path"] = TCHAR_TO_UTF8(*AnimMontagePtr.ToSoftObjectPath().ToString());
		}
	}
	else if (UObject* AnimMontageObject = ReadObjectProperty(Config, TEXT("AnimMontage")))
	{
		Result["anim_montage_path"] = TCHAR_TO_UTF8(*AnimMontageObject->GetPathName());
	}
	return Result;
}

static UObject* ReadObjectProperty(UObject* Owner, const TCHAR* PropertyName)
{
	if (!Owner)
	{
		return nullptr;
	}

	FObjectPropertyBase* Prop = CastField<FObjectPropertyBase>(Owner->GetClass()->FindPropertyByName(PropertyName));
	if (!Prop)
	{
		return nullptr;
	}
	return Prop->GetObjectPropertyValue_InContainer(Owner);
}

static bool ConfigureInstancedObjectProperty(
	UObject* Owner,
	const TCHAR* PropertyName,
	const sol::table& Spec,
	FString& OutError,
	TArray<FString>* OutWarnings)
{
	if (!Owner)
	{
		OutError = TEXT("owner object is invalid");
		return false;
	}

	FObjectPropertyBase* Prop = CastField<FObjectPropertyBase>(Owner->GetClass()->FindPropertyByName(PropertyName));
	if (!Prop)
	{
		OutError = FString::Printf(TEXT("%s does not expose %s"), *Owner->GetClass()->GetName(), PropertyName);
		return false;
	}

	UObject* Config = Prop->GetObjectPropertyValue_InContainer(Owner);
	sol::object ClassObj = Spec.get<sol::object>("class");
	if (!ClassObj.valid() || ClassObj == sol::lua_nil)
	{
		ClassObj = Spec.get<sol::object>("class_path");
	}
	if (!ClassObj.valid() || ClassObj == sol::lua_nil)
	{
		ClassObj = Spec.get<sol::object>("type");
	}

	if (ClassObj.valid() && ClassObj != sol::lua_nil)
	{
		if (!ClassObj.is<std::string>())
		{
			OutError = FString::Printf(TEXT("%s.class must be a class path or class name"), PropertyName);
			return false;
		}

		UClass* ConfigClass = ResolveClassByLuaName(NeoLuaStr::ToFString(ClassObj.as<std::string>()));
		if (!ConfigClass ||
			(Prop->PropertyClass && !ConfigClass->IsChildOf(Prop->PropertyClass)) ||
			ConfigClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			OutError = FString::Printf(TEXT("%s.class is not a concrete %s: %s"),
				PropertyName,
				Prop->PropertyClass ? *Prop->PropertyClass->GetName() : TEXT("UObject"),
				*NeoLuaStr::ToFString(ClassObj.as<std::string>()));
			return false;
		}

		if (!Config || Config->GetClass() != ConfigClass)
		{
			Config = NewObject<UObject>(Owner, ConfigClass, NAME_None, RF_Transactional);
			if (!Config)
			{
				OutError = FString::Printf(TEXT("failed to create %s"), *ConfigClass->GetName());
				return false;
			}
			Prop->SetObjectPropertyValue_InContainer(Owner, Config);
		}
	}

	if (!Config)
	{
		OutError = FString::Printf(TEXT("%s has no object; provide class=\"/Script/...\""), PropertyName);
		return false;
	}

	sol::object PropsObj = Spec.get<sol::object>("properties");
	if (PropsObj.valid() && PropsObj != sol::lua_nil)
	{
		if (!PropsObj.is<sol::table>())
		{
			OutError = FString::Printf(TEXT("%s.properties must be a table"), PropertyName);
			return false;
		}
		Config->Modify();
		if (!NeoLuaProperty::ApplyTable(Config, PropsObj.as<sol::table>(), OutError, OutWarnings))
		{
			return false;
		}
	}

	return true;
}

static sol::table BehaviorDefinitionsToLua(sol::state_view& Lua, const TArray<TObjectPtr<USmartObjectBehaviorDefinition>>& Definitions)
{
	sol::table Arr = Lua.create_table();
	int OutIdx = 1;
	for (int32 Index = 0; Index < Definitions.Num(); ++Index)
	{
		const TObjectPtr<USmartObjectBehaviorDefinition>& BehaviorDef = Definitions[Index];
		if (BehaviorDef)
		{
			sol::table Entry = Lua.create_table();
			Entry["index"] = Index + 1;
			Entry["class"] = TCHAR_TO_UTF8(*BehaviorDef->GetClass()->GetName());
			Entry["class_path"] = TCHAR_TO_UTF8(*BehaviorDef->GetClass()->GetPathName());
			Entry["properties"] = NeoLuaProperty::ReadAsTable(BehaviorDef, Lua);
			if (UObject* StateTree = InvokeObjectReturnFunction(BehaviorDef, TEXT("GetStateTree")))
			{
				Entry["state_tree_path"] = TCHAR_TO_UTF8(*StateTree->GetPathName());
			}
			if (UObject* Config = ReadObjectProperty(BehaviorDef, TEXT("GameplayBehaviorConfig")))
			{
				Entry["gameplay_behavior_config"] = BehaviorConfigToLua(Lua, Config);
			}
			Arr[OutIdx++] = Entry;
		}
	}
	return Arr;
}

static sol::table GameplayTagQueryToLua(sol::state_view& Lua, const FGameplayTagQuery& Query)
{
	sol::table Result = Lua.create_table();
	Result["is_empty"] = Query.IsEmpty();
	Result["description"] = TCHAR_TO_UTF8(*Query.GetDescription());

	sol::table Tags = Lua.create_table();
	int32 Index = 1;
	for (const FGameplayTag& Tag : Query.GetGameplayTagArray())
	{
		Tags[Index++] = TCHAR_TO_UTF8(*Tag.ToString());
	}
	Result["tags"] = Tags;
	Result["tag_count"] = Index - 1;
	return Result;
}

static bool BuildGameplayTagQueryExpression(const sol::table& Spec, FGameplayTagQueryExpression& OutExpression, FString& OutError)
{
	std::string OpStr = Spec.get_or("operator", std::string("all"));
	OpStr = Spec.get_or("op", OpStr);
	FString Op = NeoLuaStr::ToFString(OpStr);
	if (Op.Equals(TEXT("all"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("all_tags"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AllTagsMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.AllTagsMatch();
	}
	else if (Op.Equals(TEXT("any"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("any_tags"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AnyTagsMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.AnyTagsMatch();
	}
	else if (Op.Equals(TEXT("none"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("no"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("no_tags"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("NoTagsMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.NoTagsMatch();
	}
	else if (Op.Equals(TEXT("all_exact"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("exact_all"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AllTagsExactMatch"), ESearchCase::IgnoreCase))
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		OutExpression.AllTagsExactMatch();
#else
		OutError = TEXT("exact tag matching requires UE 5.7 or newer");
		return false;
#endif
	}
	else if (Op.Equals(TEXT("any_exact"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("exact_any"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AnyTagsExactMatch"), ESearchCase::IgnoreCase))
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		OutExpression.AnyTagsExactMatch();
#else
		OutError = TEXT("exact tag matching requires UE 5.7 or newer");
		return false;
#endif
	}
	else if (Op.Equals(TEXT("all_expr"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AllExprMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.AllExprMatch();
	}
	else if (Op.Equals(TEXT("any_expr"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("AnyExprMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.AnyExprMatch();
	}
	else if (Op.Equals(TEXT("no_expr"), ESearchCase::IgnoreCase) || Op.Equals(TEXT("NoExprMatch"), ESearchCase::IgnoreCase))
	{
		OutExpression.NoExprMatch();
	}
	else
	{
		OutError = FString::Printf(TEXT("unknown tag query op '%s'"), *Op);
		return false;
	}

	sol::object TagsObj = Spec.get<sol::object>("tags");
	if ((!TagsObj.valid() || TagsObj == sol::lua_nil) && !OutExpression.UsesExprSet() && Spec[1].valid())
	{
		TagsObj = Spec;
	}
	if (TagsObj.valid() && TagsObj != sol::lua_nil && !OutExpression.UsesExprSet())
	{
		FGameplayTagContainer Tags = ParseTagContainer(TagsObj);
		OutExpression.AddTags(Tags);
	}

	sol::object ExprsObj = Spec.get<sol::object>("exprs");
	if (!ExprsObj.valid() || ExprsObj == sol::lua_nil)
	{
		ExprsObj = Spec.get<sol::object>("expressions");
	}
	if (ExprsObj.valid() && ExprsObj != sol::lua_nil)
	{
		if (!OutExpression.UsesExprSet())
		{
			OutError = FString::Printf(TEXT("tag query op '%s' accepts tags, not nested exprs"), *Op);
			return false;
		}
		if (!ExprsObj.is<sol::table>())
		{
			OutError = TEXT("exprs must be a Lua sequence");
			return false;
		}

		sol::table Exprs = ExprsObj.as<sol::table>();
		for (int32 ExprIndex = 1; Exprs[ExprIndex].valid(); ++ExprIndex)
		{
			sol::object ExprObj = Exprs[ExprIndex];
			if (!ExprObj.is<sol::table>())
			{
				OutError = FString::Printf(TEXT("exprs[%d] must be a table"), ExprIndex);
				return false;
			}

			FGameplayTagQueryExpression ChildExpression;
			if (!BuildGameplayTagQueryExpression(ExprObj.as<sol::table>(), ChildExpression, OutError))
			{
				return false;
			}
			OutExpression.AddExpr(ChildExpression);
		}
	}

	return true;
}

static bool BuildGameplayTagQueryFromLua(const sol::object& QueryObj, FGameplayTagQuery& OutQuery, FString& OutError)
{
	if (!QueryObj.valid() || QueryObj == sol::lua_nil)
	{
		OutQuery.Clear();
		return true;
	}

	if (QueryObj.is<bool>() && !QueryObj.as<bool>())
	{
		OutQuery.Clear();
		return true;
	}

	if (QueryObj.is<std::string>())
	{
		FGameplayTagContainer Tags = ParseTagContainer(QueryObj);
		OutQuery = Tags.IsEmpty() ? FGameplayTagQuery() : FGameplayTagQuery::MakeQuery_MatchAllTags(Tags);
		return true;
	}

	if (!QueryObj.is<sol::table>())
	{
		OutError = TEXT("tag query must be a string, false/nil, or table");
		return false;
	}

	sol::table Spec = QueryObj.as<sol::table>();
	FGameplayTagQueryExpression RootExpression;
	if (!BuildGameplayTagQueryExpression(Spec, RootExpression, OutError))
	{
		return false;
	}

	FString Description = NeoLuaStr::ToFString(Spec.get_or("description", std::string("")));
	OutQuery = FGameplayTagQuery::BuildQuery(RootExpression, Description);
	return true;
}

static const char* WorldConditionOperatorToString(EWorldConditionOperator Operator)
{
	switch (Operator)
	{
	case EWorldConditionOperator::Copy: return "Copy";
	case EWorldConditionOperator::And: return "And";
	case EWorldConditionOperator::Or: return "Or";
	default: return "And";
	}
}

static bool ParseWorldConditionOperator(const FString& Str, EWorldConditionOperator& OutOperator)
{
	if (Str.Equals(TEXT("Copy"), ESearchCase::IgnoreCase)) { OutOperator = EWorldConditionOperator::Copy; return true; }
	if (Str.Equals(TEXT("And"), ESearchCase::IgnoreCase)) { OutOperator = EWorldConditionOperator::And; return true; }
	if (Str.Equals(TEXT("Or"), ESearchCase::IgnoreCase)) { OutOperator = EWorldConditionOperator::Or; return true; }
	return false;
}

static FString NormalizeWorldConditionTarget(const FString& Target)
{
	if (Target.Equals(TEXT("object"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("object_runtime"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("runtime_object"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("smart_object"), ESearchCase::IgnoreCase))
	{
		return TEXT("FSmartObjectWorldConditionObjectTagQuery");
	}

	if (Target.Equals(TEXT("slot"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("slot_runtime"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("runtime_slot"), ESearchCase::IgnoreCase))
	{
		return TEXT("FSmartObjectWorldConditionSlotTagQuery");
	}

	if (Target.Equals(TEXT("actor"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("smart_object_actor"), ESearchCase::IgnoreCase) ||
		Target.Equals(TEXT("owner_actor"), ESearchCase::IgnoreCase))
	{
		return TEXT("FWorldCondition_SmartObjectActorTagQuery");
	}

	return FString();
}

static FProperty* FindWorldConditionEditableConditionsProperty()
{
	return FWorldConditionQueryDefinition::StaticStruct()->FindPropertyByName(TEXT("EditableConditions"));
}

static TArray<FWorldConditionEditable>* GetEditableWorldConditionRows(FWorldConditionQueryDefinition& QueryDefinition)
{
	FProperty* Prop = FindWorldConditionEditableConditionsProperty();
	return Prop ? Prop->ContainerPtrToValuePtr<TArray<FWorldConditionEditable>>(&QueryDefinition) : nullptr;
}

static const TArray<FWorldConditionEditable>* GetEditableWorldConditionRowsConst(const FWorldConditionQueryDefinition& QueryDefinition)
{
	FProperty* Prop = FindWorldConditionEditableConditionsProperty();
	return Prop ? Prop->ContainerPtrToValuePtr<TArray<FWorldConditionEditable>>(&QueryDefinition) : nullptr;
}

static UScriptStruct* ResolveSmartObjectWorldConditionStruct(const FString& TypeName)
{
	if (TypeName.IsEmpty())
	{
		return nullptr;
	}

	FString TypeNameNoPrefix = TypeName;
	TypeNameNoPrefix.RemoveFromStart(TEXT("F"), ESearchCase::CaseSensitive);

	if (UScriptStruct* ExactStruct = FindObject<UScriptStruct>(nullptr, *TypeName))
	{
		if (ExactStruct->IsChildOf(FWorldConditionBase::StaticStruct()))
		{
			return ExactStruct;
		}
	}

	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		UScriptStruct* Struct = *It;
		if (!Struct || !Struct->IsChildOf(FWorldConditionBase::StaticStruct()))
		{
			continue;
		}

		const FString StructName = Struct->GetName();
		FString ShortName = StructName;
		ShortName.RemoveFromStart(TEXT("F"), ESearchCase::CaseSensitive);
		if (StructName.Equals(TypeName, ESearchCase::IgnoreCase) ||
			StructName.Equals(TypeNameNoPrefix, ESearchCase::IgnoreCase) ||
			ShortName.Equals(TypeName, ESearchCase::IgnoreCase) ||
			ShortName.Equals(TypeNameNoPrefix, ESearchCase::IgnoreCase) ||
			Struct->GetPathName().Equals(TypeName, ESearchCase::IgnoreCase) ||
			Struct->GetDisplayNameText().ToString().Equals(TypeName, ESearchCase::IgnoreCase))
		{
			return Struct;
		}
	}

	return nullptr;
}

static sol::table WorldConditionRowToLua(sol::state_view& Lua, const FWorldConditionEditable& Row, int32 Index)
{
	sol::table Result = Lua.create_table();
	Result["index"] = Index + 1;
	Result["expression_depth"] = Row.ExpressionDepth;
	Result["operator"] = WorldConditionOperatorToString(Row.Operator);
	Result["invert"] = Row.bInvert;
	Result["is_empty"] = !Row.Condition.IsValid();

	if (Row.Condition.IsValid())
	{
		const UScriptStruct* Struct = Row.Condition.GetScriptStruct();
		Result["type"] = Struct ? TCHAR_TO_UTF8(*Struct->GetName()) : "";
		Result["type_path"] = Struct ? TCHAR_TO_UTF8(*Struct->GetPathName()) : "";
		Result["display_name"] = Struct ? TCHAR_TO_UTF8(*Struct->GetDisplayNameText().ToString()) : "";
		Result["properties"] = NeoLuaProperty::ReadStructAsTable(Struct, Row.Condition.GetMemory(), Lua);

		if (FStructProperty* TagQueryProp = Struct ? FindFProperty<FStructProperty>(Struct, TEXT("TagQuery")) : nullptr)
		{
			if (TagQueryProp->Struct == FGameplayTagQuery::StaticStruct())
			{
				const FGameplayTagQuery* TagQuery = TagQueryProp->ContainerPtrToValuePtr<FGameplayTagQuery>(Row.Condition.GetMemory());
				if (TagQuery)
				{
					Result["tag_query"] = GameplayTagQueryToLua(Lua, *TagQuery);
				}
			}
		}
	}

	return Result;
}

static sol::table WorldConditionRowsToLua(sol::state_view& Lua, const FWorldConditionQueryDefinition& QueryDefinition)
{
	sol::table Result = Lua.create_table();
	const TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRowsConst(QueryDefinition);
	if (!Rows)
	{
		return Result;
	}

	for (int32 Index = 0; Index < Rows->Num(); ++Index)
	{
		Result[Index + 1] = WorldConditionRowToLua(Lua, (*Rows)[Index], Index);
	}
	return Result;
}

static bool ApplyTagQuerySugarToCondition(FWorldConditionEditable& Row, const sol::table& Params, FString& OutError)
{
	if (!Row.Condition.IsValid())
	{
		return true;
	}

	const UScriptStruct* Struct = Row.Condition.GetScriptStruct();
	FStructProperty* TagQueryProp = Struct ? FindFProperty<FStructProperty>(Struct, TEXT("TagQuery")) : nullptr;
	if (!TagQueryProp || TagQueryProp->Struct != FGameplayTagQuery::StaticStruct())
	{
		return true;
	}

	sol::object TagQueryObj = Params.get<sol::object>("tag_query");
	if (!TagQueryObj.valid() || TagQueryObj == sol::lua_nil)
	{
		TagQueryObj = Params.get<sol::object>("tags");
	}
	if (!TagQueryObj.valid() || TagQueryObj == sol::lua_nil)
	{
		return true;
	}

	FGameplayTagQuery Query;
	if (!BuildGameplayTagQueryFromLua(TagQueryObj, Query, OutError))
	{
		return false;
	}

	FGameplayTagQuery* TargetQuery = TagQueryProp->ContainerPtrToValuePtr<FGameplayTagQuery>(Row.Condition.GetMutableMemory());
	if (TargetQuery)
	{
		*TargetQuery = Query;
	}
	return true;
}

static bool ConfigureWorldConditionRowFromLua(FWorldConditionEditable& Row, const sol::table& Params, FString& OutError)
{
	sol::optional<int> DepthOpt = Params.get<sol::optional<int>>("expression_depth");
	if (!DepthOpt.has_value())
	{
		DepthOpt = Params.get<sol::optional<int>>("indent");
	}
	if (DepthOpt.has_value())
	{
		Row.ExpressionDepth = static_cast<uint8>(FMath::Clamp(DepthOpt.value(), 0, UE::WorldCondition::MaxExpressionDepth - 1));
	}

	sol::optional<std::string> OperatorOpt = Params.get<sol::optional<std::string>>("operator");
	if (OperatorOpt.has_value())
	{
		EWorldConditionOperator Operator;
		const FString OperatorStr = NeoLuaStr::ToFStringOpt(OperatorOpt);
		if (!ParseWorldConditionOperator(OperatorStr, Operator))
		{
			OutError = FString::Printf(TEXT("unknown operator '%s' (expected Copy, And, Or)"), *OperatorStr);
			return false;
		}
		Row.Operator = Operator;
	}

	sol::optional<bool> InvertOpt = Params.get<sol::optional<bool>>("invert");
	if (!InvertOpt.has_value())
	{
		InvertOpt = Params.get<sol::optional<bool>>("bInvert");
	}
	if (InvertOpt.has_value())
	{
		Row.bInvert = InvertOpt.value();
	}

	sol::object PropertiesObj = Params.get<sol::object>("properties");
	if (PropertiesObj.valid() && PropertiesObj != sol::lua_nil)
	{
		if (!Row.Condition.IsValid())
		{
			OutError = TEXT("cannot apply properties to an empty condition row");
			return false;
		}
		if (!PropertiesObj.is<sol::table>())
		{
			OutError = TEXT("properties must be a table");
			return false;
		}

		TArray<FString> Warnings;
		if (!NeoLuaProperty::ApplyTableToStruct(Row.Condition.GetScriptStruct(), Row.Condition.GetMutableMemory(), nullptr, PropertiesObj.as<sol::table>(), OutError, &Warnings))
		{
			if (OutError.IsEmpty() && Warnings.Num() > 0)
			{
				OutError = FString::Join(Warnings, TEXT("; "));
			}
			return false;
		}
	}

	return ApplyTagQuerySugarToCondition(Row, Params, OutError);
}

static bool AddWorldConditionRowFromLua(FWorldConditionQueryDefinition& QueryDefinition, const sol::table& Params, FString& OutError)
{
	std::string TypeStr = Params.get_or("struct", std::string(""));
	TypeStr = Params.get_or("type", TypeStr);
	if (TypeStr.empty())
	{
		TypeStr = Params.get_or("condition", std::string(""));
	}
	if (TypeStr.empty())
	{
		std::string TargetStr = Params.get_or("tag_target", std::string(""));
		TargetStr = Params.get_or("target", TargetStr);
		const FString Target = NeoLuaStr::ToFString(TargetStr);
		const FString SugarType = NormalizeWorldConditionTarget(Target);
		if (!SugarType.IsEmpty())
		{
			TypeStr = TCHAR_TO_UTF8(*SugarType);
		}
	}
	if (TypeStr.empty())
	{
		OutError = TEXT("type/struct is required, or use target='object_runtime'|'slot_runtime'|'smart_object_actor'");
		return false;
	}

	UScriptStruct* ConditionStruct = ResolveSmartObjectWorldConditionStruct(NeoLuaStr::ToFString(TypeStr));
	if (!ConditionStruct)
	{
		OutError = FString::Printf(TEXT("world condition struct not found: %s"), UTF8_TO_TCHAR(TypeStr.c_str()));
		return false;
	}

	FWorldConditionEditable NewRow;
	NewRow.Condition.InitializeAs(ConditionStruct);
	if (!ConfigureWorldConditionRowFromLua(NewRow, Params, OutError))
	{
		return false;
	}

	TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(QueryDefinition);
	if (!Rows)
	{
		OutError = TEXT("could not access FWorldConditionQueryDefinition::EditableConditions");
		return false;
	}

	const int32 InsertIndex = Params.get_or("index", Rows->Num() + 1) - 1;
	if (InsertIndex < 0 || InsertIndex > Rows->Num())
	{
		OutError = FString::Printf(TEXT("index out of range (valid: 1..%d)"), Rows->Num() + 1);
		return false;
	}

	Rows->Insert(MoveTemp(NewRow), InsertIndex);
	return true;
}

static bool InitializeSmartObjectWorldConditions(USmartObjectDefinition* Def, FWorldConditionQueryDefinition& QueryDefinition, FString& OutError)
{
	if (!Def)
	{
		OutError = TEXT("SmartObjectDefinition is null");
		return false;
	}

	QueryDefinition.SetSchemaClass(Def->GetWorldConditionSchemaClass());
	if (!QueryDefinition.Initialize(Def))
	{
		OutError = TEXT("FWorldConditionQueryDefinition::Initialize failed");
		return false;
	}
	return true;
}

static FProperty* FindSmartObjectDefaultBehaviorDefinitionsProperty()
{
	return USmartObjectDefinition::StaticClass()->FindPropertyByName(TEXT("DefaultBehaviorDefinitions"));
}

static TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* GetDefaultBehaviorDefinitions(USmartObjectDefinition* Def)
{
	if (!Def)
	{
		return nullptr;
	}

	FProperty* Prop = FindSmartObjectDefaultBehaviorDefinitionsProperty();
	return Prop ? Prop->ContainerPtrToValuePtr<TArray<TObjectPtr<USmartObjectBehaviorDefinition>>>(Def) : nullptr;
}

static const char* SlotShapeToString(ESmartObjectSlotShape Shape)
{
	switch (Shape)
	{
	case ESmartObjectSlotShape::Circle:    return "Circle";
	case ESmartObjectSlotShape::Rectangle: return "Rectangle";
	default:                               return "Circle";
	}
}

static bool ParseSlotShape(const FString& Str, ESmartObjectSlotShape& OutShape)
{
	if (Str.Equals(TEXT("Circle"), ESearchCase::IgnoreCase))    { OutShape = ESmartObjectSlotShape::Circle;    return true; }
	if (Str.Equals(TEXT("Rectangle"), ESearchCase::IgnoreCase)) { OutShape = ESmartObjectSlotShape::Rectangle; return true; }
	return false;
}

static sol::table SlotToLua(sol::state_view& Lua, const USmartObjectDefinition* Def, const FSmartObjectSlotDefinition& Slot, int32 Index)
{
	sol::table T = Lua.create_table();
	T["index"] = Index + 1; // 1-based for Lua

#if WITH_EDITORONLY_DATA
	T["name"] = TCHAR_TO_UTF8(*Slot.Name.ToString());
	T["color"] = Lua.create_table_with(
		"r", Slot.DEBUG_DrawColor.R,
		"g", Slot.DEBUG_DrawColor.G,
		"b", Slot.DEBUG_DrawColor.B,
		"a", Slot.DEBUG_DrawColor.A);
	T["draw_size"] = Slot.DEBUG_DrawSize;
	T["draw_shape"] = SlotShapeToString(Slot.DEBUG_DrawShape);
#endif

	T["offset"] = Lua.create_table_with(
		"x", static_cast<double>(Slot.Offset.X),
		"y", static_cast<double>(Slot.Offset.Y),
		"z", static_cast<double>(Slot.Offset.Z));

	T["rotation"] = Lua.create_table_with(
		"pitch", static_cast<double>(Slot.Rotation.Pitch),
		"yaw", static_cast<double>(Slot.Rotation.Yaw),
		"roll", static_cast<double>(Slot.Rotation.Roll));

	T["enabled"] = Slot.bEnabled;
	T["has_user_tag_filter"] = !Slot.UserTagFilter.IsEmpty();
	T["user_tag_filter"] = GameplayTagQueryToLua(Lua, Slot.UserTagFilter);
	T["has_preconditions"] = Slot.SelectionPreconditions.IsValid();
	T["preconditions"] = WorldConditionRowsToLua(Lua, Slot.SelectionPreconditions);
	T["precondition_count"] = GetEditableWorldConditionRowsConst(Slot.SelectionPreconditions)
		? GetEditableWorldConditionRowsConst(Slot.SelectionPreconditions)->Num()
		: 0;
	T["activity_tags"] = TagContainerToLua(Lua, Slot.ActivityTags);

	// Effective tags after merging policy is applied
	if (Def)
	{
		FGameplayTagContainer MergedTags;
		Def->GetSlotActivityTags(Slot, MergedTags);
		T["effective_activity_tags"] = TagContainerToLua(Lua, MergedTags);
	}

	T["runtime_tags"] = TagContainerToLua(Lua, Slot.RuntimeTags);
	T["behavior_definition_count"] = Slot.BehaviorDefinitions.Num();

	// List behavior definition class names
	sol::table BehaviorDefs = Lua.create_table();
	int BIdx = 1;
	for (const TObjectPtr<USmartObjectBehaviorDefinition>& BehaviorDef : Slot.BehaviorDefinitions)
	{
		if (BehaviorDef)
		{
			BehaviorDefs[BIdx++] = TCHAR_TO_UTF8(*BehaviorDef->GetClass()->GetName());
		}
	}
	T["behavior_definitions"] = BehaviorDefs;
	T["behavior_definition_details"] = BehaviorDefinitionsToLua(Lua, Slot.BehaviorDefinitions);

	return T;
}

#if WITH_EDITOR
static FProperty* FindSmartObjectSlotsProperty()
{
	return USmartObjectDefinition::StaticClass()->FindPropertyByName(TEXT("Slots"));
}

static FProperty* FindSmartObjectSlotMemberProperty(const TCHAR* PropertyName)
{
	return FSmartObjectSlotDefinition::StaticStruct()->FindPropertyByName(PropertyName);
}

static FProperty* FindSmartObjectDefinitionProperty(const TCHAR* PropertyName)
{
	return USmartObjectDefinition::StaticClass()->FindPropertyByName(PropertyName);
}

static UClass* ResolveSmartObjectBehaviorDefinitionClass(const FString& ClassName)
{
	if (ClassName.IsEmpty())
	{
		return nullptr;
	}

	UClass* Class = FindObject<UClass>(nullptr, *ClassName);
	if (!Class)
	{
		Class = StaticLoadClass(USmartObjectBehaviorDefinition::StaticClass(), nullptr, *ClassName);
	}

	if (!Class && !ClassName.Contains(TEXT("/")) && !ClassName.Contains(TEXT(".")))
	{
		const FString WithoutUPrefix = ClassName.StartsWith(TEXT("U")) ? ClassName.RightChop(1) : ClassName;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Candidate = *It;
			if (!Candidate || Candidate->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated))
			{
				continue;
			}
			if (!Candidate->IsChildOf(USmartObjectBehaviorDefinition::StaticClass()))
			{
				continue;
			}

			const FString CandidateName = Candidate->GetName();
			const FString CandidateWithoutUPrefix = CandidateName.StartsWith(TEXT("U")) ? CandidateName.RightChop(1) : CandidateName;
			if (CandidateName.Equals(ClassName, ESearchCase::IgnoreCase) ||
				CandidateWithoutUPrefix.Equals(ClassName, ESearchCase::IgnoreCase) ||
				CandidateName.Equals(WithoutUPrefix, ESearchCase::IgnoreCase))
			{
				Class = Candidate;
				break;
			}
		}
	}

	if (!Class ||
		!Class->IsChildOf(USmartObjectBehaviorDefinition::StaticClass()) ||
		Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return nullptr;
	}

	return Class;
}

static int32 FindCompatibleBehaviorDefinitionIndex(const TArray<TObjectPtr<USmartObjectBehaviorDefinition>>& Definitions, UClass* BehaviorClass)
{
	for (int32 Index = 0; Index < Definitions.Num(); ++Index)
	{
		const USmartObjectBehaviorDefinition* Definition = Definitions[Index];
		if (Definition &&
			(Definition->GetClass()->IsChildOf(BehaviorClass) || BehaviorClass->IsChildOf(Definition->GetClass())))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

static void FinalizeSmartObjectBehaviorDefinitionsChange(
	USmartObjectDefinition* Def,
	FProperty* BehaviorDefinitionsProp,
	EPropertyChangeType::Type ChangeType,
	int32 SlotIndex,
	int32 BehaviorDefinitionIndex)
{
	if (!Def || !BehaviorDefinitionsProp)
	{
		return;
	}

	FProperty* SlotsProp = FindSmartObjectSlotsProperty();
	FProperty* ActiveMemberProperty = SlotIndex != INDEX_NONE ? SlotsProp : BehaviorDefinitionsProp;
	if (!ActiveMemberProperty)
	{
		return;
	}

	FEditPropertyChain PropertyChain;
	PropertyChain.AddTail(ActiveMemberProperty);
	if (BehaviorDefinitionsProp != ActiveMemberProperty)
	{
		PropertyChain.AddTail(BehaviorDefinitionsProp);
	}
	PropertyChain.SetActiveMemberPropertyNode(ActiveMemberProperty);
	PropertyChain.SetActivePropertyNode(BehaviorDefinitionsProp);

	FPropertyChangedEvent ChangeEvent(BehaviorDefinitionsProp, ChangeType);
	ChangeEvent.SetActiveMemberProperty(ActiveMemberProperty);
	ChangeEvent.ObjectIteratorIndex = 0;

	TArray<TMap<FString, int32>> ArrayIndicesPerObject;
	ArrayIndicesPerObject.AddDefaulted();
	if (SlotIndex != INDEX_NONE && SlotsProp)
	{
		ArrayIndicesPerObject[0].Add(SlotsProp->GetName(), SlotIndex);
	}
	if (BehaviorDefinitionIndex != INDEX_NONE)
	{
		ArrayIndicesPerObject[0].Add(BehaviorDefinitionsProp->GetName(), BehaviorDefinitionIndex);
	}
	ChangeEvent.SetArrayIndexPerObject(ArrayIndicesPerObject);

	FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangeEvent);
	ChainEvent.ObjectIteratorIndex = 0;
	static_cast<UObject*>(Def)->PostEditChangeChainProperty(ChainEvent);
	Def->MarkPackageDirty();
	Def->Validate();
}

static void FinalizeSmartObjectSlotChange(USmartObjectDefinition* Def, FProperty* ChangedProperty, EPropertyChangeType::Type ChangeType, int32 SlotIndex)
{
	FProperty* SlotsProp = FindSmartObjectSlotsProperty();
	if (!Def || !SlotsProp)
	{
		return;
	}

	if (!ChangedProperty)
	{
		ChangedProperty = SlotsProp;
	}

	FEditPropertyChain PropertyChain;
	PropertyChain.AddTail(SlotsProp);
	if (ChangedProperty != SlotsProp)
	{
		PropertyChain.AddTail(ChangedProperty);
	}
	PropertyChain.SetActiveMemberPropertyNode(SlotsProp);
	PropertyChain.SetActivePropertyNode(ChangedProperty);

	FPropertyChangedEvent ChangeEvent(ChangedProperty, ChangeType);
	ChangeEvent.SetActiveMemberProperty(SlotsProp);
	ChangeEvent.ObjectIteratorIndex = 0;

	TArray<TMap<FString, int32>> ArrayIndicesPerObject;
	ArrayIndicesPerObject.AddDefaulted();
	if (SlotIndex != INDEX_NONE)
	{
		ArrayIndicesPerObject[0].Add(SlotsProp->GetName(), SlotIndex);
	}
	ChangeEvent.SetArrayIndexPerObject(ArrayIndicesPerObject);

	FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangeEvent);
	ChainEvent.ObjectIteratorIndex = 0;
	static_cast<UObject*>(Def)->PostEditChangeChainProperty(ChainEvent);
	Def->MarkPackageDirty();
	Def->Validate();
}

static void FinalizeSmartObjectDefinitionChange(USmartObjectDefinition* Def, FProperty* ChangedProperty, EPropertyChangeType::Type ChangeType)
{
	if (!Def)
	{
		return;
	}

	FPropertyChangedEvent Event(ChangedProperty, ChangeType);
	Def->PostEditChangeProperty(Event);
	Def->MarkPackageDirty();
	Def->Validate();
}

static bool ResolveWorldConditionQueryScope(
	USmartObjectDefinition* Def,
	const sol::table& Params,
	FWorldConditionQueryDefinition*& OutQueryDefinition,
	FProperty*& OutChangedProperty,
	int32& OutSlotIndex,
	FString& OutScope,
	FString& OutError)
{
	OutQueryDefinition = nullptr;
	OutChangedProperty = nullptr;
	OutSlotIndex = INDEX_NONE;

	sol::optional<int> SlotOpt = Params.get<sol::optional<int>>("slot");
	OutScope = NeoLuaStr::ToFString(Params.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "definition"));

	if (OutScope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
	{
		if (!SlotOpt.has_value())
		{
			OutError = TEXT("slot scope requires slot=1");
			return false;
		}

		OutSlotIndex = SlotOpt.value() - 1;
		if (!Def->IsValidSlotIndex(OutSlotIndex))
		{
			OutError = FString::Printf(TEXT("invalid slot index (valid: 1..%d)"), Def->GetSlots().Num());
			return false;
		}

		OutQueryDefinition = &Def->GetMutableSlot(OutSlotIndex).SelectionPreconditions;
		OutChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("SelectionPreconditions"));
		return true;
	}

	if (OutScope.Equals(TEXT("definition"), ESearchCase::IgnoreCase) ||
		OutScope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
	{
		OutScope = TEXT("definition");
		OutQueryDefinition = &Def->GetMutablePreconditions();
		OutChangedProperty = FindSmartObjectDefinitionProperty(TEXT("Preconditions"));
		return true;
	}

	OutError = FString::Printf(TEXT("invalid scope '%s'. Valid: definition, slot"), *OutScope);
	return false;
}

static bool FinalizeWorldConditionQueryChange(
	USmartObjectDefinition* Def,
	FWorldConditionQueryDefinition& QueryDefinition,
	FProperty* ChangedProperty,
	EPropertyChangeType::Type ChangeType,
	int32 SlotIndex,
	FString& OutError)
{
	if (!InitializeSmartObjectWorldConditions(Def, QueryDefinition, OutError))
	{
		return false;
	}

	if (SlotIndex != INDEX_NONE)
	{
		FinalizeSmartObjectSlotChange(Def, ChangedProperty, ChangeType, SlotIndex);
	}
	else
	{
		FinalizeSmartObjectDefinitionChange(Def, ChangedProperty, ChangeType);
	}
	return true;
}
#endif

// ============================================================================
// BINDING
// ============================================================================

static TArray<FLuaFunctionDoc> SmartObjectDocs = {};

static void BindSmartObject(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("_enrich_smart_object", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		USmartObjectDefinition* Def = NeoLuaAsset::Resolve<USmartObjectDefinition>(FPath);
		if (!Def) return;

		// ---- help text ----
		AssetObj["_help_text"] =
			"SmartObjectDefinition enrichment methods:\n"
			"\n"
			"info() — structured summary:\n"
			"  slot_count, activity_tags, user_tag_filter, user_tag_filter_empty,\n"
			"  preconditions, precondition_count, has_preconditions,\n"
			"  activity_tags_merging_policy, user_tags_filtering_policy,\n"
			"  default_behavior_definition_count, default_behavior_definitions,\n"
			"  world_condition_schema, is_valid\n"
			"\n"
			"info(\"validate\") — runs full validation, returns {valid, errors}\n"
			"\n"
				"list(\"slots\") — array of slot details:\n"
				"  index (1-based), name, offset {x,y,z}, rotation {pitch,yaw,roll},\n"
				"  enabled, activity_tags, effective_activity_tags, runtime_tags,\n"
				"  behavior_definitions, user_tag_filter, preconditions,\n"
				"  has_user_tag_filter, has_preconditions,\n"
				"  color, draw_size, draw_shape\n"
				"list(\"behavior_definitions\", {scope=\"default\"|\"slot\", slot=1})\n"
				"  Lists default or slot behavior definition classes.\n"
				"list(\"preconditions\", {scope=\"definition\"|\"slot\", slot=1})\n"
				"list(\"user_tag_filter\", {scope=\"definition\"|\"slot\", slot=1})\n"
				"list(\"precondition_types\")\n"
				"  Lists allowed world-condition row structs for this SmartObject schema.\n"
				"\n"
				"add(\"slot\", {offset={x,y,z}, rotation={pitch,yaw,roll}, enabled=true,\n"
				"             name=\"SlotName\", activity_tags=\"Tag1,Tag2\", runtime_tags=\"Tag3\"})\n"
				"  Adds a new slot. All fields optional (defaults: origin, no rotation, enabled).\n"
				"add(\"behavior_definition\", {scope=\"default\"|\"slot\", slot=1, class=\"/Script/...\"})\n"
				"  Adds a concrete USmartObjectBehaviorDefinition instanced subobject.\n"
				"add(\"precondition\", {scope=\"definition\"|\"slot\", slot=1, type=\"...\",\n"
				"                    operator=\"And\"|\"Or\", expression_depth=0,\n"
				"                    invert=false, properties={...}})\n"
				"add(\"tag_precondition\", {scope=\"definition\"|\"slot\", slot=1,\n"
				"                        target=\"object_runtime\"|\"slot_runtime\"|\"smart_object_actor\",\n"
				"                        tag_query={op=\"all\"|\"any\"|\"none\", tags={...}}})\n"
				"\n"
				"remove(\"slot\", index) — removes slot at 1-based index.\n"
				"remove(\"behavior_definition\", {scope=\"default\"|\"slot\", slot=1, index=1})\n"
				"remove(\"precondition\", {scope=\"definition\"|\"slot\", slot=1, index=1})\n"
				"\n"
			"configure(\"slot\", index, {offset, rotation, enabled, name, activity_tags,\n"
			"          runtime_tags, user_tag_filter, clear_user_tag_filter,\n"
			"          clear_preconditions, color, draw_size, draw_shape})\n"
			"  Modifies slot at 1-based index. Only provided fields are changed.\n"
			"  draw_shape: Circle, Rectangle\n"
			"\n"
				"configure(\"definition\", {activity_tags, activity_tags_merging_policy,\n"
				"          user_tags_filtering_policy, user_tag_filter, clear_user_tag_filter,\n"
				"          clear_preconditions})\n"
				"  Modifies definition-level settings.\n"
				"  Merging policies: Combine, Override\n"
				"  Filtering policies: NoFilter, Combine, Override\n"
				"configure(\"behavior_definition\", {scope=\"default\"|\"slot\", slot=1,\n"
				"          index=1, properties={...}, state_tree=\"/Game/...\",\n"
				"          gameplay_behavior_config={class=\"/Script/...\", properties={...}}})\n"
				"  Modifies reflected editable UPROPERTYs and supported instanced behavior config.\n"
				"configure(\"precondition\", {scope=\"definition\"|\"slot\", slot=1, index=1,\n"
				"          operator, expression_depth, invert, properties, tag_query})\n";

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [Def, &Session](sol::table /*self*/, sol::optional<std::string> WhatOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);

			if (!IsValid(Def))
			{
				Session.Log(TEXT("[FAIL] info -> asset no longer valid"));
				return sol::lua_nil;
			}

			// ---- info("validate") ----
			if (WhatOpt.has_value())
			{
				FString WhatStr = NeoLuaStr::ToFStringOpt(WhatOpt);
				if (WhatStr.Equals(TEXT("validate"), ESearchCase::IgnoreCase))
				{
					sol::table Result = Lua.create_table();
					sol::table ErrorArr = Lua.create_table();
					int Idx = 1;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
					TArray<TPair<EMessageSeverity::Type, FText>> Errors;
					bool bIsValid = Def->Validate(&Errors);
					for (const auto& Err : Errors)
					{
						sol::table E = Lua.create_table();
						switch (Err.Key)
						{
						case EMessageSeverity::Error:   E["severity"] = "error"; break;
						case EMessageSeverity::Warning: E["severity"] = "warning"; break;
						case EMessageSeverity::Info:    E["severity"] = "info"; break;
						default:                        E["severity"] = "info"; break;
						}
						E["message"] = TCHAR_TO_UTF8(*Err.Value.ToString());
						ErrorArr[Idx++] = E;
					}
#else
					TArray<FText> Errors;
					bool bIsValid = Def->Validate(&Errors);
					for (const auto& Err : Errors)
					{
						sol::table E = Lua.create_table();
						E["severity"] = "error";
						E["message"] = TCHAR_TO_UTF8(*Err.ToString());
						ErrorArr[Idx++] = E;
					}
#endif
					Result["valid"] = bIsValid;
					Result["errors"] = ErrorArr;

					Session.Log(FString::Printf(TEXT("[OK] info(\"validate\") -> valid=%s, %d messages"),
						bIsValid ? TEXT("true") : TEXT("false"), Errors.Num()));
					return Result;
				}

				Session.Log(FString::Printf(TEXT("[FAIL] info(\"%s\") -> unknown. Valid: validate (or no argument for summary)"), *WhatStr));
				return sol::lua_nil;
			}

			// ---- info() — general summary ----
			sol::table Result = Lua.create_table();

			Result["slot_count"] = Def->GetSlots().Num();
			Result["activity_tags"] = TagContainerToLua(Lua, Def->GetActivityTags());
			Result["user_tag_filter_empty"] = Def->GetUserTagFilter().IsEmpty();
			Result["user_tag_filter"] = GameplayTagQueryToLua(Lua, Def->GetUserTagFilter());
			Result["has_preconditions"] = Def->GetPreconditions().IsValid();
			Result["preconditions"] = WorldConditionRowsToLua(Lua, Def->GetPreconditions());
			Result["precondition_count"] = GetEditableWorldConditionRowsConst(Def->GetPreconditions())
				? GetEditableWorldConditionRowsConst(Def->GetPreconditions())->Num()
				: 0;
			Result["activity_tags_merging_policy"] = TagMergingPolicyToString(Def->GetActivityTagsMergingPolicy());
			Result["user_tags_filtering_policy"] = TagFilteringPolicyToString(Def->GetUserTagsFilteringPolicy());

			// Validation status
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
			if (Def->HasBeenValidated())
			{
				Result["is_valid"] = Def->IsDefinitionValid();
			}
			else
			{
				Result["is_valid"] = sol::lua_nil;
			}
#endif

			// Default behavior definitions count (private, use reflection)
			static FProperty* DefBehaviorProp = USmartObjectDefinition::StaticClass()->FindPropertyByName(TEXT("DefaultBehaviorDefinitions"));
			if (DefBehaviorProp)
			{
				const TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* Defs = DefBehaviorProp->ContainerPtrToValuePtr<TArray<TObjectPtr<USmartObjectBehaviorDefinition>>>(Def);
				if (Defs)
				{
					Result["default_behavior_definition_count"] = Defs->Num();

					sol::table DefNames = Lua.create_table();
					int Idx = 1;
						for (const auto& BDef : *Defs)
						{
							if (BDef)
							{
								DefNames[Idx++] = TCHAR_TO_UTF8(*BDef->GetClass()->GetName());
							}
						}
						Result["default_behavior_definitions"] = DefNames;
						Result["default_behavior_definition_details"] = BehaviorDefinitionsToLua(Lua, *Defs);
					}
				}

			// World condition schema
			const USmartObjectWorldConditionSchema* Schema = Def->GetWorldConditionSchema();
			if (Schema)
			{
				Result["world_condition_schema"] = TCHAR_TO_UTF8(*Schema->GetClass()->GetName());
			}
			else
			{
				Result["world_condition_schema"] = sol::lua_nil;
			}

			Session.Log(FString::Printf(TEXT("[OK] info() -> SmartObjectDefinition, %d slots"), Def->GetSlots().Num()));
			return Result;
		});

		// ================================================================
		// list("slots")
		// ================================================================
			AssetObj.set_function("list", [Def, &Session](sol::table /*self*/, std::string What,
				sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);

			if (!IsValid(Def))
			{
				Session.Log(TEXT("[FAIL] list -> asset no longer valid"));
				return sol::lua_nil;
			}

			FString WhatStr = NeoLuaStr::ToFString(What);

			if (WhatStr.Equals(TEXT("slots"), ESearchCase::IgnoreCase))
			{
				TConstArrayView<FSmartObjectSlotDefinition> Slots = Def->GetSlots();
				sol::table Result = Lua.create_table();

				for (int32 i = 0; i < Slots.Num(); ++i)
				{
					Result[i + 1] = SlotToLua(Lua, Def, Slots[i], i);
				}

					Session.Log(FString::Printf(TEXT("[OK] list(\"slots\") -> %d slots"), Slots.Num()));
					return Result;
				}

				if (WhatStr.Equals(TEXT("behavior_definitions"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("behavior_definition"), ESearchCase::IgnoreCase))
				{
					FString Scope = TEXT("default");
					int32 SlotIdx = INDEX_NONE;
					if (OptsOpt.has_value())
					{
						sol::table Opts = OptsOpt.value();
						sol::optional<int> SlotOpt = Opts.get<sol::optional<int>>("slot");
						Scope = NeoLuaStr::ToFString(Opts.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "default"));
						if (SlotOpt.has_value())
						{
							SlotIdx = SlotOpt.value() - 1;
						}
					}

					if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
					{
						if (!Def->IsValidSlotIndex(SlotIdx))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] list(\"behavior_definitions\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
							return sol::lua_nil;
						}
						const FSmartObjectSlotDefinition& Slot = Def->GetSlots()[SlotIdx];
						Session.Log(FString::Printf(TEXT("[OK] list(\"behavior_definitions\", slot=%d) -> %d"), SlotIdx + 1, Slot.BehaviorDefinitions.Num()));
						return BehaviorDefinitionsToLua(Lua, Slot.BehaviorDefinitions);
					}

					if (!Scope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] list(\"behavior_definitions\") -> invalid scope '%s'. Valid: default, slot"), *Scope));
						return sol::lua_nil;
					}

					TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* DefaultDefinitions = GetDefaultBehaviorDefinitions(Def);
					if (!DefaultDefinitions)
					{
						Session.Log(TEXT("[FAIL] list(\"behavior_definitions\") -> could not access DefaultBehaviorDefinitions"));
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] list(\"behavior_definitions\", default) -> %d"), DefaultDefinitions->Num()));
					return BehaviorDefinitionsToLua(Lua, *DefaultDefinitions);
				}

				if (WhatStr.Equals(TEXT("preconditions"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("precondition"), ESearchCase::IgnoreCase))
				{
					FString Scope = TEXT("definition");
					int32 SlotIdx = INDEX_NONE;
					const FWorldConditionQueryDefinition* QueryDefinition = &Def->GetPreconditions();
					if (OptsOpt.has_value())
					{
						sol::table Opts = OptsOpt.value();
						sol::optional<int> SlotOpt = Opts.get<sol::optional<int>>("slot");
						Scope = NeoLuaStr::ToFString(Opts.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "definition"));
						if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
						{
							if (!SlotOpt.has_value())
							{
								Session.Log(TEXT("[FAIL] list(\"preconditions\") -> slot scope requires slot=1"));
								return sol::lua_nil;
							}
							SlotIdx = SlotOpt.value() - 1;
							if (!Def->IsValidSlotIndex(SlotIdx))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] list(\"preconditions\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
								return sol::lua_nil;
							}
							QueryDefinition = &Def->GetSlots()[SlotIdx].SelectionPreconditions;
						}
						else if (!Scope.Equals(TEXT("definition"), ESearchCase::IgnoreCase) &&
							!Scope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] list(\"preconditions\") -> invalid scope '%s'. Valid: definition, slot"), *Scope));
							return sol::lua_nil;
						}
					}

					sol::table Rows = WorldConditionRowsToLua(Lua, *QueryDefinition);
					Session.Log(FString::Printf(TEXT("[OK] list(\"preconditions\") -> %d rows"),
						GetEditableWorldConditionRowsConst(*QueryDefinition) ? GetEditableWorldConditionRowsConst(*QueryDefinition)->Num() : 0));
					return Rows;
				}

				if (WhatStr.Equals(TEXT("user_tag_filter"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("tag_filter"), ESearchCase::IgnoreCase))
				{
					if (OptsOpt.has_value())
					{
						sol::table Opts = OptsOpt.value();
						sol::optional<int> SlotOpt = Opts.get<sol::optional<int>>("slot");
						const FString Scope = NeoLuaStr::ToFString(Opts.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "definition"));
						if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
						{
							if (!SlotOpt.has_value())
							{
								Session.Log(TEXT("[FAIL] list(\"user_tag_filter\") -> slot scope requires slot=1"));
								return sol::lua_nil;
							}
							const int32 SlotIdx = SlotOpt.value() - 1;
							if (!Def->IsValidSlotIndex(SlotIdx))
							{
								Session.Log(FString::Printf(TEXT("[FAIL] list(\"user_tag_filter\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
								return sol::lua_nil;
							}
							return GameplayTagQueryToLua(Lua, Def->GetSlots()[SlotIdx].UserTagFilter);
						}
					}
					return GameplayTagQueryToLua(Lua, Def->GetUserTagFilter());
				}

				if (WhatStr.Equals(TEXT("precondition_types"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("world_condition_types"), ESearchCase::IgnoreCase))
				{
					sol::table Result = Lua.create_table();
					int32 OutIdx = 1;
					for (TObjectIterator<UScriptStruct> It; It; ++It)
					{
						UScriptStruct* Struct = *It;
						if (!Struct ||
							Struct->HasMetaData(TEXT("Hidden")) ||
							Struct->HasAnyFlags(RF_ClassDefaultObject) ||
							!Struct->IsChildOf(FWorldConditionBase::StaticStruct()))
						{
							continue;
						}

						sol::table Entry = Lua.create_table();
						Entry["type"] = TCHAR_TO_UTF8(*Struct->GetName());
						Entry["type_path"] = TCHAR_TO_UTF8(*Struct->GetPathName());
						Entry["display_name"] = TCHAR_TO_UTF8(*Struct->GetDisplayNameText().ToString());
						Entry["has_tag_query"] = FindFProperty<FStructProperty>(Struct, TEXT("TagQuery")) != nullptr;
						Result[OutIdx++] = Entry;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"precondition_types\") -> %d types"), OutIdx - 1));
					return Result;
				}

				Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown category. Valid: slots, behavior_definitions, preconditions, user_tag_filter, precondition_types"), *WhatStr));
				return sol::lua_nil;
			});

		// ================================================================
		// add("slot", opts?)
		// ================================================================
		AssetObj.set_function("add", [Def, &Session](sol::table /*self*/, std::string What,
			sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);

			if (!IsValid(Def))
			{
				Session.Log(TEXT("[FAIL] add -> asset no longer valid"));
				return sol::lua_nil;
			}

				FString WhatStr = NeoLuaStr::ToFString(What);

				if (WhatStr.Equals(TEXT("behavior_definition"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("behavior_definitions"), ESearchCase::IgnoreCase))
				{
#if WITH_EDITOR
					if (!OptsOpt.has_value())
					{
						Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> params required: {scope=\"default\"|\"slot\", slot=1, class=\"/Script/...\"}"));
						return sol::lua_nil;
					}

					sol::table Opts = OptsOpt.value();
					std::string ClassStr = Opts.get_or<std::string>("class", "");
					if (ClassStr.empty()) ClassStr = Opts.get_or<std::string>("class_path", "");
					if (ClassStr.empty()) ClassStr = Opts.get_or<std::string>("type", "");
					if (ClassStr.empty())
					{
						Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> class/class_path required"));
						return sol::lua_nil;
					}

					UClass* BehaviorClass = ResolveSmartObjectBehaviorDefinitionClass(NeoLuaStr::ToFString(ClassStr));
					if (!BehaviorClass)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"behavior_definition\") -> class is not a concrete USmartObjectBehaviorDefinition: %s"), UTF8_TO_TCHAR(ClassStr.c_str())));
						return sol::lua_nil;
					}

					sol::optional<int> SlotOpt = Opts.get<sol::optional<int>>("slot");
					FString Scope = NeoLuaStr::ToFString(Opts.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "default"));
					TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* TargetDefinitions = nullptr;
					FProperty* BehaviorDefinitionsProp = nullptr;
					int32 SlotIdx = INDEX_NONE;

					if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
					{
						if (!SlotOpt.has_value())
						{
							Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> slot scope requires slot=1"));
							return sol::lua_nil;
						}

						SlotIdx = SlotOpt.value() - 1;
						if (!Def->IsValidSlotIndex(SlotIdx))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] add(\"behavior_definition\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
							return sol::lua_nil;
						}

						TargetDefinitions = &Def->GetMutableSlot(SlotIdx).BehaviorDefinitions;
						BehaviorDefinitionsProp = FindSmartObjectSlotMemberProperty(TEXT("BehaviorDefinitions"));
					}
					else if (Scope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
					{
						TargetDefinitions = GetDefaultBehaviorDefinitions(Def);
						BehaviorDefinitionsProp = FindSmartObjectDefaultBehaviorDefinitionsProperty();
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"behavior_definition\") -> invalid scope '%s'. Valid: default, slot"), *Scope));
						return sol::lua_nil;
					}

					if (!TargetDefinitions || !BehaviorDefinitionsProp)
					{
						Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> could not access target BehaviorDefinitions array"));
						return sol::lua_nil;
					}

					const int32 ExistingIndex = FindCompatibleBehaviorDefinitionIndex(*TargetDefinitions, BehaviorClass);
					if (ExistingIndex != INDEX_NONE)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"behavior_definition\") -> compatible behavior definition already exists at index %d"), ExistingIndex + 1));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Add Behavior Definition")));
					Def->Modify();

					USmartObjectBehaviorDefinition* NewDefinition = NewObject<USmartObjectBehaviorDefinition>(
						Def, BehaviorClass, NAME_None, RF_Transactional);
					if (!NewDefinition)
					{
						Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> NewObject failed"));
						return sol::lua_nil;
					}

					const int32 NewIndex = TargetDefinitions->Add(NewDefinition);
					FinalizeSmartObjectBehaviorDefinitionsChange(Def, BehaviorDefinitionsProp, EPropertyChangeType::ArrayAdd, SlotIdx, NewIndex);

					Session.Log(FString::Printf(TEXT("[OK] add(\"behavior_definition\") -> %s index %d"),
						SlotIdx == INDEX_NONE ? TEXT("default") : TEXT("slot"), NewIndex + 1));

					sol::table Result = Lua.create_table();
					Result["index"] = NewIndex + 1;
					Result["scope"] = SlotIdx == INDEX_NONE ? "default" : "slot";
					if (SlotIdx != INDEX_NONE) Result["slot"] = SlotIdx + 1;
					Result["class"] = TCHAR_TO_UTF8(*NewDefinition->GetClass()->GetName());
					Result["class_path"] = TCHAR_TO_UTF8(*NewDefinition->GetClass()->GetPathName());
					return Result;
#else
					Session.Log(TEXT("[FAIL] add(\"behavior_definition\") -> editor-only operation"));
					return sol::lua_nil;
#endif
				}

				if (WhatStr.Equals(TEXT("precondition"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("preconditions"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("tag_precondition"), ESearchCase::IgnoreCase))
				{
#if WITH_EDITOR
					if (!OptsOpt.has_value())
					{
						Session.Log(TEXT("[FAIL] add(\"precondition\") -> params required: {scope=\"definition\"|\"slot\", slot=1, type=\"...\", properties={...}}"));
						return sol::lua_nil;
					}

					sol::table Params = OptsOpt.value();
					if (WhatStr.Equals(TEXT("tag_precondition"), ESearchCase::IgnoreCase) && !Params["type"].valid() && !Params["target"].valid())
					{
						Params["target"] = "object_runtime";
					}

					FWorldConditionQueryDefinition* QueryDefinition = nullptr;
					FProperty* ChangedProperty = nullptr;
					int32 SlotIdx = INDEX_NONE;
					FString Scope;
					FString Error;
					if (!ResolveWorldConditionQueryScope(Def, Params, QueryDefinition, ChangedProperty, SlotIdx, Scope, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"precondition\") -> %s"), *Error));
						return sol::lua_nil;
					}

					TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(*QueryDefinition);
					const int32 OldCount = Rows ? Rows->Num() : 0;

					const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Add Precondition")));
					Def->Modify();
					if (!AddWorldConditionRowFromLua(*QueryDefinition, Params, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"precondition\") -> %s"), *Error));
						return sol::lua_nil;
					}

					if (!FinalizeWorldConditionQueryChange(Def, *QueryDefinition, ChangedProperty, EPropertyChangeType::ArrayAdd, SlotIdx, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"precondition\") -> %s"), *Error));
						return sol::lua_nil;
					}

					Rows = GetEditableWorldConditionRows(*QueryDefinition);
					const int32 NewIndex = Params.get_or("index", OldCount + 1);
					Session.Log(FString::Printf(TEXT("[OK] add(\"precondition\") -> %s row %d"), *Scope, NewIndex));
					return Rows && Rows->IsValidIndex(NewIndex - 1)
						? sol::make_object(Lua, WorldConditionRowToLua(Lua, (*Rows)[NewIndex - 1], NewIndex - 1))
						: sol::make_object(Lua, true);
#else
					Session.Log(TEXT("[FAIL] add(\"precondition\") -> editor-only operation"));
					return sol::lua_nil;
#endif
				}

				if (!WhatStr.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: slot, behavior_definition, precondition, tag_precondition"), *WhatStr));
					return sol::lua_nil;
				}

#if WITH_EDITOR
			const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Add Slot")));
			Def->Modify();

			// Access private Slots TArray via reflection (GetMutableSlots() returns TArrayView which can't AddDefaulted)
			static FProperty* SlotsProp = FindSmartObjectSlotsProperty();
			if (!SlotsProp)
			{
				Session.Log(TEXT("[FAIL] add(\"slot\") -> could not find Slots property"));
				return sol::lua_nil;
			}
			TArray<FSmartObjectSlotDefinition>* SlotsArr = SlotsProp->ContainerPtrToValuePtr<TArray<FSmartObjectSlotDefinition>>(Def);
			if (!SlotsArr)
			{
				Session.Log(TEXT("[FAIL] add(\"slot\") -> could not access Slots array"));
				return sol::lua_nil;
			}

			FSmartObjectSlotDefinition& NewSlot = SlotsArr->AddDefaulted_GetRef();

			// Apply optional parameters
			if (OptsOpt.has_value())
			{
				sol::table Opts = OptsOpt.value();

				sol::optional<sol::table> OffsetOpt = Opts.get<sol::optional<sol::table>>("offset");
				if (OffsetOpt.has_value())
				{
					sol::table O = OffsetOpt.value();
					NewSlot.Offset.X = static_cast<float>(O.get_or("x", 0.0));
					NewSlot.Offset.Y = static_cast<float>(O.get_or("y", 0.0));
					NewSlot.Offset.Z = static_cast<float>(O.get_or("z", 0.0));
				}

				sol::optional<sol::table> RotOpt = Opts.get<sol::optional<sol::table>>("rotation");
				if (RotOpt.has_value())
				{
					sol::table R = RotOpt.value();
					NewSlot.Rotation.Pitch = static_cast<float>(R.get_or("pitch", 0.0));
					NewSlot.Rotation.Yaw = static_cast<float>(R.get_or("yaw", 0.0));
					NewSlot.Rotation.Roll = static_cast<float>(R.get_or("roll", 0.0));
				}

				sol::optional<bool> EnabledOpt = Opts.get<sol::optional<bool>>("enabled");
				if (EnabledOpt.has_value())
				{
					NewSlot.bEnabled = EnabledOpt.value();
				}

#if WITH_EDITORONLY_DATA
				sol::optional<std::string> NameOpt = Opts.get<sol::optional<std::string>>("name");
				if (NameOpt.has_value())
				{
					NewSlot.Name = FName(UTF8_TO_TCHAR(NameOpt.value().c_str()));
				}
#endif

				sol::object ActivityTagsObj = Opts.get<sol::object>("activity_tags");
				if (ActivityTagsObj.valid() && ActivityTagsObj.get_type() != sol::type::lua_nil)
				{
					NewSlot.ActivityTags = ParseTagContainer(ActivityTagsObj);
				}

				sol::object RuntimeTagsObj = Opts.get<sol::object>("runtime_tags");
				if (RuntimeTagsObj.valid() && RuntimeTagsObj.get_type() != sol::type::lua_nil)
				{
					NewSlot.RuntimeTags = ParseTagContainer(RuntimeTagsObj);
				}
			}

			int32 NewIndex = SlotsArr->Num(); // 1-based
			FinalizeSmartObjectSlotChange(Def, SlotsProp, EPropertyChangeType::ArrayAdd, NewIndex - 1);

			Session.Log(FString::Printf(TEXT("[OK] add(\"slot\") -> slot %d added"), NewIndex));

			sol::table Result = Lua.create_table();
			Result["index"] = NewIndex;
			return Result;
#else
			Session.Log(TEXT("[FAIL] add(\"slot\") -> editor-only operation"));
			return sol::lua_nil;
#endif
		});

		// ================================================================
			// remove("slot", index)
			// ================================================================
			AssetObj.set_function("remove", [Def, &Session](sol::table /*self*/, std::string What,
				sol::variadic_args Va, sol::this_state S) -> sol::object
			{
				sol::state_view Lua(S);

			if (!IsValid(Def))
			{
				Session.Log(TEXT("[FAIL] remove -> asset no longer valid"));
				return sol::lua_nil;
				}

				FString WhatStr = NeoLuaStr::ToFString(What);
				if (WhatStr.Equals(TEXT("behavior_definition"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("behavior_definitions"), ESearchCase::IgnoreCase))
				{
#if WITH_EDITOR
					if (Va.size() < 1 || !Va[0].is<sol::table>())
					{
						Session.Log(TEXT("[FAIL] remove(\"behavior_definition\") -> params required: {scope=\"default\"|\"slot\", slot=1, index=1}"));
						return sol::lua_nil;
					}

					sol::table Params = Va[0].as<sol::table>();
					sol::optional<int> IndexOpt = Params.get<sol::optional<int>>("index");
					if (!IndexOpt.has_value())
					{
						Session.Log(TEXT("[FAIL] remove(\"behavior_definition\") -> index required"));
						return sol::lua_nil;
					}

					sol::optional<int> SlotOpt = Params.get<sol::optional<int>>("slot");
					FString Scope = NeoLuaStr::ToFString(Params.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "default"));
					TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* TargetDefinitions = nullptr;
					FProperty* BehaviorDefinitionsProp = nullptr;
					int32 SlotIdx = INDEX_NONE;

					if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
					{
						if (!SlotOpt.has_value())
						{
							Session.Log(TEXT("[FAIL] remove(\"behavior_definition\") -> slot scope requires slot=1"));
							return sol::lua_nil;
						}
						SlotIdx = SlotOpt.value() - 1;
						if (!Def->IsValidSlotIndex(SlotIdx))
						{
							Session.Log(FString::Printf(TEXT("[FAIL] remove(\"behavior_definition\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
							return sol::lua_nil;
						}
						TargetDefinitions = &Def->GetMutableSlot(SlotIdx).BehaviorDefinitions;
						BehaviorDefinitionsProp = FindSmartObjectSlotMemberProperty(TEXT("BehaviorDefinitions"));
					}
					else if (Scope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
					{
						TargetDefinitions = GetDefaultBehaviorDefinitions(Def);
						BehaviorDefinitionsProp = FindSmartObjectDefaultBehaviorDefinitionsProperty();
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"behavior_definition\") -> invalid scope '%s'. Valid: default, slot"), *Scope));
						return sol::lua_nil;
					}

					if (!TargetDefinitions || !BehaviorDefinitionsProp)
					{
						Session.Log(TEXT("[FAIL] remove(\"behavior_definition\") -> could not access target BehaviorDefinitions array"));
						return sol::lua_nil;
					}

					const int32 BehaviorIdx = IndexOpt.value() - 1;
					if (!TargetDefinitions->IsValidIndex(BehaviorIdx))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"behavior_definition\", index=%d) -> invalid index (valid: 1..%d)"),
							IndexOpt.value(), TargetDefinitions->Num()));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Remove Behavior Definition")));
					Def->Modify();
					TargetDefinitions->RemoveAt(BehaviorIdx);
					FinalizeSmartObjectBehaviorDefinitionsChange(Def, BehaviorDefinitionsProp, EPropertyChangeType::ArrayRemove, SlotIdx, BehaviorIdx);

					Session.Log(FString::Printf(TEXT("[OK] remove(\"behavior_definition\", index=%d) -> removed"), IndexOpt.value()));
					return sol::make_object(Lua, true);
#else
					Session.Log(TEXT("[FAIL] remove(\"behavior_definition\") -> editor-only operation"));
					return sol::lua_nil;
#endif
				}

				if (WhatStr.Equals(TEXT("precondition"), ESearchCase::IgnoreCase) ||
					WhatStr.Equals(TEXT("preconditions"), ESearchCase::IgnoreCase))
				{
#if WITH_EDITOR
					if (Va.size() < 1 || !Va[0].is<sol::table>())
					{
						Session.Log(TEXT("[FAIL] remove(\"precondition\") -> params required: {scope=\"definition\"|\"slot\", slot=1, index=1}"));
						return sol::lua_nil;
					}

					sol::table Params = Va[0].as<sol::table>();
					FWorldConditionQueryDefinition* QueryDefinition = nullptr;
					FProperty* ChangedProperty = nullptr;
					int32 SlotIdx = INDEX_NONE;
					FString Scope;
					FString Error;
					if (!ResolveWorldConditionQueryScope(Def, Params, QueryDefinition, ChangedProperty, SlotIdx, Scope, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"precondition\") -> %s"), *Error));
						return sol::lua_nil;
					}

					TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(*QueryDefinition);
					if (!Rows)
					{
						Session.Log(TEXT("[FAIL] remove(\"precondition\") -> could not access EditableConditions"));
						return sol::lua_nil;
					}

					sol::optional<int> IndexOpt = Params.get<sol::optional<int>>("index");
					if (!IndexOpt.has_value())
					{
						Session.Log(TEXT("[FAIL] remove(\"precondition\") -> index required"));
						return sol::lua_nil;
					}

					const int32 RowIdx = IndexOpt.value() - 1;
					if (!Rows->IsValidIndex(RowIdx))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"precondition\") -> invalid index (valid: 1..%d)"), Rows->Num()));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Remove Precondition")));
					Def->Modify();
					Rows->RemoveAt(RowIdx);
					if (!FinalizeWorldConditionQueryChange(Def, *QueryDefinition, ChangedProperty, EPropertyChangeType::ArrayRemove, SlotIdx, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"precondition\") -> %s"), *Error));
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] remove(\"precondition\") -> %s row %d removed"), *Scope, IndexOpt.value()));
					return sol::make_object(Lua, true);
#else
					Session.Log(TEXT("[FAIL] remove(\"precondition\") -> editor-only operation"));
					return sol::lua_nil;
#endif
				}

				if (!WhatStr.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: slot, behavior_definition, precondition"), *WhatStr));
					return sol::lua_nil;
				}

				if (Va.size() < 1 || !Va[0].is<int>())
				{
					Session.Log(TEXT("[FAIL] remove(\"slot\", index) -> index required"));
					return sol::lua_nil;
				}
				int Index = Va[0].as<int>();

#if WITH_EDITOR
				int32 SlotIdx = Index - 1; // Convert from 1-based Lua to 0-based

			if (!Def->IsValidSlotIndex(SlotIdx))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"slot\", %d) -> invalid index (valid: 1..%d)"),
					Index, Def->GetSlots().Num()));
				return sol::lua_nil;
			}

			const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Remove Slot")));
			Def->Modify();

			static FProperty* SlotsProp = FindSmartObjectSlotsProperty();
			if (!SlotsProp)
			{
				Session.Log(TEXT("[FAIL] remove(\"slot\") -> could not find Slots property"));
				return sol::lua_nil;
			}
			TArray<FSmartObjectSlotDefinition>* SlotsArr = SlotsProp->ContainerPtrToValuePtr<TArray<FSmartObjectSlotDefinition>>(Def);
			if (!SlotsArr)
			{
				Session.Log(TEXT("[FAIL] remove(\"slot\") -> could not access Slots array"));
				return sol::lua_nil;
			}

			SlotsArr->RemoveAt(SlotIdx);

			FinalizeSmartObjectSlotChange(Def, SlotsProp, EPropertyChangeType::ArrayRemove, SlotIdx);

			Session.Log(FString::Printf(TEXT("[OK] remove(\"slot\", %d) -> removed, %d slots remain"),
				Index, SlotsArr->Num()));
			return sol::make_object(Lua, true);
#else
			Session.Log(TEXT("[FAIL] remove(\"slot\") -> editor-only operation"));
			return sol::lua_nil;
#endif
		});

		// ================================================================
		// configure("slot", index, params) or configure("definition", params)
		// ================================================================
		AssetObj.set_function("configure", [Def, &Session](sol::table /*self*/, std::string What,
			sol::variadic_args Va, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);

			if (!IsValid(Def))
			{
				Session.Log(TEXT("[FAIL] configure -> asset no longer valid"));
				return sol::lua_nil;
			}

			FString WhatStr = NeoLuaStr::ToFString(What);

			// ---- configure("definition", params) ----
			if (WhatStr.Equals(TEXT("definition"), ESearchCase::IgnoreCase))
			{
				if (Va.size() < 1 || !Va[0].is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"definition\", params) -> params table required"));
					return sol::lua_nil;
				}
				sol::table Params = Va[0].as<sol::table>();

				const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Configure Definition")));
				Def->Modify();
				bool bModified = false;
				FString Changes;

				// Activity tags
				sol::object ActivityTagsObj = Params.get<sol::object>("activity_tags");
				if (ActivityTagsObj.valid() && ActivityTagsObj.get_type() != sol::type::lua_nil)
				{
					Def->SetActivityTags(ParseTagContainer(ActivityTagsObj));
					Changes += TEXT(" activity_tags=set");
					bModified = true;
				}

				// Activity tags merging policy
				sol::optional<std::string> MergingOpt = Params.get<sol::optional<std::string>>("activity_tags_merging_policy");
				if (MergingOpt.has_value())
				{
					FString MStr = NeoLuaStr::ToFStringOpt(MergingOpt);
					ESmartObjectTagMergingPolicy Policy;
					if (ParseTagMergingPolicy(MStr, Policy))
					{
						Def->SetActivityTagsMergingPolicy(Policy);
						Changes += FString::Printf(TEXT(" activity_tags_merging_policy=%s"), *MStr);
						bModified = true;
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] configure -> invalid activity_tags_merging_policy '%s'. Valid: Combine, Override"), *MStr));
					}
				}

				// User tags filtering policy
				sol::optional<std::string> FilteringOpt = Params.get<sol::optional<std::string>>("user_tags_filtering_policy");
				if (FilteringOpt.has_value())
				{
					FString FStr = NeoLuaStr::ToFStringOpt(FilteringOpt);
					ESmartObjectTagFilteringPolicy Policy;
					if (ParseTagFilteringPolicy(FStr, Policy))
					{
						Def->SetUserTagsFilteringPolicy(Policy);
						Changes += FString::Printf(TEXT(" user_tags_filtering_policy=%s"), *FStr);
						bModified = true;
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] configure -> invalid user_tags_filtering_policy '%s'. Valid: NoFilter, Combine, Override"), *FStr));
					}
				}

				sol::object UserTagFilterObj = Params.get<sol::object>("user_tag_filter");
				if (!UserTagFilterObj.valid() || UserTagFilterObj == sol::lua_nil)
				{
					UserTagFilterObj = Params.get<sol::object>("tag_filter");
				}
				if (UserTagFilterObj.valid() && UserTagFilterObj != sol::lua_nil)
				{
					FGameplayTagQuery Query;
					FString Error;
					if (!BuildGameplayTagQueryFromLua(UserTagFilterObj, Query, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"definition\") -> %s"), *Error));
						return sol::lua_nil;
					}
					Def->SetUserTagFilter(Query);
					Changes += TEXT(" user_tag_filter=set");
					bModified = true;
				}

				if (Params.get_or("clear_user_tag_filter", false) || Params.get_or("clear_tag_filter", false))
				{
					FGameplayTagQuery EmptyQuery;
					Def->SetUserTagFilter(EmptyQuery);
					Changes += TEXT(" user_tag_filter=cleared");
					bModified = true;
				}

				if (Params.get_or("clear_preconditions", false))
				{
					FWorldConditionQueryDefinition& QueryDefinition = Def->GetMutablePreconditions();
					TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(QueryDefinition);
					if (!Rows)
					{
						Session.Log(TEXT("[FAIL] configure(\"definition\") -> could not access EditableConditions"));
						return sol::lua_nil;
					}
					FString Error;
					Rows->Reset();
					if (!InitializeSmartObjectWorldConditions(Def, QueryDefinition, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"definition\") -> %s"), *Error));
						return sol::lua_nil;
					}
					Changes += TEXT(" preconditions=cleared");
					bModified = true;
				}

				if (bModified)
				{
					FinalizeSmartObjectDefinitionChange(Def, nullptr, EPropertyChangeType::ValueSet);
					Session.Log(FString::Printf(TEXT("[OK] configure(\"definition\",%s)"), *Changes.TrimStart()));
					return sol::make_object(Lua, true);
				}

				Session.Log(TEXT("[OK] configure(\"definition\") -> nothing changed. Valid keys: activity_tags, activity_tags_merging_policy, user_tags_filtering_policy, user_tag_filter, clear_user_tag_filter, clear_preconditions"));
				return sol::make_object(Lua, true);
			}

			// ---- configure("slot", index, params) ----
			if (WhatStr.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
			{
				if (Va.size() < 2 || !Va[0].is<int>() || !Va[1].is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"slot\", index, params) -> index (number) and params (table) required"));
					return sol::lua_nil;
				}

				int Index = Va[0].as<int>();
				sol::table Params = Va[1].as<sol::table>();
				int32 SlotIdx = Index - 1; // 1-based to 0-based

				if (!Def->IsValidSlotIndex(SlotIdx))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\", %d) -> invalid index (valid: 1..%d)"),
						Index, Def->GetSlots().Num()));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Configure Slot")));
				Def->Modify();

				FSmartObjectSlotDefinition& Slot = Def->GetMutableSlot(SlotIdx);
				bool bModified = false;
				FString Changes;
				FProperty* LastChangedProperty = nullptr;

				// Offset
				sol::optional<sol::table> OffsetOpt = Params.get<sol::optional<sol::table>>("offset");
				if (OffsetOpt.has_value())
				{
					sol::table O = OffsetOpt.value();
					Slot.Offset.X = static_cast<float>(O.get_or("x", static_cast<double>(Slot.Offset.X)));
					Slot.Offset.Y = static_cast<float>(O.get_or("y", static_cast<double>(Slot.Offset.Y)));
					Slot.Offset.Z = static_cast<float>(O.get_or("z", static_cast<double>(Slot.Offset.Z)));
					Changes += FString::Printf(TEXT(" offset=(%.1f,%.1f,%.1f)"),
						static_cast<double>(Slot.Offset.X), static_cast<double>(Slot.Offset.Y), static_cast<double>(Slot.Offset.Z));
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("Offset"));
				}

				// Rotation
				sol::optional<sol::table> RotOpt = Params.get<sol::optional<sol::table>>("rotation");
				if (RotOpt.has_value())
				{
					sol::table R = RotOpt.value();
					Slot.Rotation.Pitch = static_cast<float>(R.get_or("pitch", static_cast<double>(Slot.Rotation.Pitch)));
					Slot.Rotation.Yaw = static_cast<float>(R.get_or("yaw", static_cast<double>(Slot.Rotation.Yaw)));
					Slot.Rotation.Roll = static_cast<float>(R.get_or("roll", static_cast<double>(Slot.Rotation.Roll)));
					Changes += FString::Printf(TEXT(" rotation=(%.1f,%.1f,%.1f)"),
						static_cast<double>(Slot.Rotation.Pitch), static_cast<double>(Slot.Rotation.Yaw), static_cast<double>(Slot.Rotation.Roll));
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("Rotation"));
				}

				// Enabled
				sol::optional<bool> EnabledOpt = Params.get<sol::optional<bool>>("enabled");
				if (EnabledOpt.has_value())
				{
					Slot.bEnabled = EnabledOpt.value();
					Changes += FString::Printf(TEXT(" enabled=%s"), Slot.bEnabled ? TEXT("true") : TEXT("false"));
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("bEnabled"));
				}

#if WITH_EDITORONLY_DATA
				// Name
				sol::optional<std::string> NameOpt = Params.get<sol::optional<std::string>>("name");
				if (NameOpt.has_value())
				{
					Slot.Name = FName(UTF8_TO_TCHAR(NameOpt.value().c_str()));
					Changes += FString::Printf(TEXT(" name=%s"), *Slot.Name.ToString());
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("Name"));
				}

				// Color
				sol::optional<sol::table> ColorOpt = Params.get<sol::optional<sol::table>>("color");
				if (ColorOpt.has_value())
				{
					sol::table C = ColorOpt.value();
					Slot.DEBUG_DrawColor.R = static_cast<uint8>(C.get_or("r", static_cast<int>(Slot.DEBUG_DrawColor.R)));
					Slot.DEBUG_DrawColor.G = static_cast<uint8>(C.get_or("g", static_cast<int>(Slot.DEBUG_DrawColor.G)));
					Slot.DEBUG_DrawColor.B = static_cast<uint8>(C.get_or("b", static_cast<int>(Slot.DEBUG_DrawColor.B)));
					Slot.DEBUG_DrawColor.A = static_cast<uint8>(C.get_or("a", static_cast<int>(Slot.DEBUG_DrawColor.A)));
					Changes += TEXT(" color=set");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("DEBUG_DrawColor"));
				}

				// Draw size
				sol::optional<double> DrawSizeOpt = Params.get<sol::optional<double>>("draw_size");
				if (DrawSizeOpt.has_value())
				{
					Slot.DEBUG_DrawSize = static_cast<float>(DrawSizeOpt.value());
					Changes += FString::Printf(TEXT(" draw_size=%.1f"), static_cast<double>(Slot.DEBUG_DrawSize));
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("DEBUG_DrawSize"));
				}

				// Draw shape
				sol::optional<std::string> DrawShapeOpt = Params.get<sol::optional<std::string>>("draw_shape");
				if (DrawShapeOpt.has_value())
				{
					FString ShapeStr = NeoLuaStr::ToFStringOpt(DrawShapeOpt);
					ESmartObjectSlotShape Shape;
					if (ParseSlotShape(ShapeStr, Shape))
					{
						Slot.DEBUG_DrawShape = Shape;
						Changes += FString::Printf(TEXT(" draw_shape=%s"), *ShapeStr);
						bModified = true;
						LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("DEBUG_DrawShape"));
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] configure -> invalid draw_shape '%s'. Valid: Circle, Rectangle"), *ShapeStr));
					}
				}
#endif

				// Activity tags
				sol::object ActivityTagsObj = Params.get<sol::object>("activity_tags");
				if (ActivityTagsObj.valid() && ActivityTagsObj.get_type() != sol::type::lua_nil)
				{
					Slot.ActivityTags = ParseTagContainer(ActivityTagsObj);
					Changes += TEXT(" activity_tags=set");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("ActivityTags"));
				}

				// Runtime tags
				sol::object RuntimeTagsObj = Params.get<sol::object>("runtime_tags");
				if (RuntimeTagsObj.valid() && RuntimeTagsObj.get_type() != sol::type::lua_nil)
				{
					Slot.RuntimeTags = ParseTagContainer(RuntimeTagsObj);
					Changes += TEXT(" runtime_tags=set");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("RuntimeTags"));
				}

				sol::object UserTagFilterObj = Params.get<sol::object>("user_tag_filter");
				if (!UserTagFilterObj.valid() || UserTagFilterObj == sol::lua_nil)
				{
					UserTagFilterObj = Params.get<sol::object>("tag_filter");
				}
				if (UserTagFilterObj.valid() && UserTagFilterObj != sol::lua_nil)
				{
					FGameplayTagQuery Query;
					FString Error;
					if (!BuildGameplayTagQueryFromLua(UserTagFilterObj, Query, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\", %d) -> %s"), Index, *Error));
						return sol::lua_nil;
					}
					Slot.UserTagFilter = Query;
					Changes += TEXT(" user_tag_filter=set");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("UserTagFilter"));
				}

				if (Params.get_or("clear_user_tag_filter", false) || Params.get_or("clear_tag_filter", false))
				{
					Slot.UserTagFilter.Clear();
					Changes += TEXT(" user_tag_filter=cleared");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("UserTagFilter"));
				}

				if (Params.get_or("clear_preconditions", false))
				{
					TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(Slot.SelectionPreconditions);
					if (!Rows)
					{
						Session.Log(TEXT("[FAIL] configure(\"slot\") -> could not access EditableConditions"));
						return sol::lua_nil;
					}
					FString Error;
					Rows->Reset();
					if (!InitializeSmartObjectWorldConditions(Def, Slot.SelectionPreconditions, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"slot\", %d) -> %s"), Index, *Error));
						return sol::lua_nil;
					}
					Changes += TEXT(" preconditions=cleared");
					bModified = true;
					LastChangedProperty = FindSmartObjectSlotMemberProperty(TEXT("SelectionPreconditions"));
				}

				if (bModified)
				{
					FinalizeSmartObjectSlotChange(Def, LastChangedProperty, EPropertyChangeType::ValueSet, SlotIdx);
					Session.Log(FString::Printf(TEXT("[OK] configure(\"slot\", %d,%s)"), Index, *Changes.TrimStart()));
					return sol::make_object(Lua, true);
				}

				Session.Log(FString::Printf(TEXT("[OK] configure(\"slot\", %d) -> nothing changed. Valid keys: offset, rotation, enabled, name, color, draw_size, draw_shape, activity_tags, runtime_tags, user_tag_filter, clear_user_tag_filter, clear_preconditions"), Index));
				return sol::make_object(Lua, true);
			}

			if (WhatStr.Equals(TEXT("behavior_definition"), ESearchCase::IgnoreCase) ||
				WhatStr.Equals(TEXT("behavior_definitions"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (Va.size() < 1 || !Va[0].is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> params required: {scope=\"default\"|\"slot\", slot=1, index=1, properties={...}, state_tree=\"/Game/...\", gameplay_behavior_config={...}}"));
					return sol::lua_nil;
				}

				sol::table Params = Va[0].as<sol::table>();
				sol::optional<int> IndexOpt = Params.get<sol::optional<int>>("index");
				if (!IndexOpt.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> index required"));
					return sol::lua_nil;
				}

				sol::object PropsObj = Params.get<sol::object>("properties");
				sol::object StateTreeObj = Params.get<sol::object>("state_tree");
				sol::object BehaviorConfigObj = Params.get<sol::object>("gameplay_behavior_config");
				const bool bHasProps = PropsObj.valid() && PropsObj != sol::lua_nil;
				const bool bHasStateTree = StateTreeObj.valid() && StateTreeObj != sol::lua_nil;
				const bool bHasBehaviorConfig = BehaviorConfigObj.valid() && BehaviorConfigObj != sol::lua_nil;
				if (!bHasProps && !bHasStateTree && !bHasBehaviorConfig)
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> properties, state_tree, or gameplay_behavior_config required"));
					return sol::lua_nil;
				}
				if (bHasProps && !PropsObj.is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> properties must be a table"));
					return sol::lua_nil;
				}
				if (bHasBehaviorConfig && !BehaviorConfigObj.is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> gameplay_behavior_config must be a table"));
					return sol::lua_nil;
				}

				sol::optional<int> SlotOpt = Params.get<sol::optional<int>>("slot");
				FString Scope = NeoLuaStr::ToFString(Params.get_or<std::string>("scope", SlotOpt.has_value() ? "slot" : "default"));
				TArray<TObjectPtr<USmartObjectBehaviorDefinition>>* TargetDefinitions = nullptr;
				FProperty* BehaviorDefinitionsProp = nullptr;
				int32 SlotIdx = INDEX_NONE;

				if (Scope.Equals(TEXT("slot"), ESearchCase::IgnoreCase))
				{
					if (!SlotOpt.has_value())
					{
						Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> slot scope requires slot=1"));
						return sol::lua_nil;
					}
					SlotIdx = SlotOpt.value() - 1;
					if (!Def->IsValidSlotIndex(SlotIdx))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> invalid slot index (valid: 1..%d)"), Def->GetSlots().Num()));
						return sol::lua_nil;
					}
					TargetDefinitions = &Def->GetMutableSlot(SlotIdx).BehaviorDefinitions;
					BehaviorDefinitionsProp = FindSmartObjectSlotMemberProperty(TEXT("BehaviorDefinitions"));
				}
				else if (Scope.Equals(TEXT("default"), ESearchCase::IgnoreCase))
				{
					TargetDefinitions = GetDefaultBehaviorDefinitions(Def);
					BehaviorDefinitionsProp = FindSmartObjectDefaultBehaviorDefinitionsProperty();
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> invalid scope '%s'. Valid: default, slot"), *Scope));
					return sol::lua_nil;
				}

				if (!TargetDefinitions || !BehaviorDefinitionsProp)
				{
					Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> could not access target BehaviorDefinitions array"));
					return sol::lua_nil;
				}

				const int32 BehaviorIdx = IndexOpt.value() - 1;
				if (!TargetDefinitions->IsValidIndex(BehaviorIdx) || !(*TargetDefinitions)[BehaviorIdx])
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> invalid index (valid: 1..%d)"), TargetDefinitions->Num()));
					return sol::lua_nil;
				}

				USmartObjectBehaviorDefinition* BehaviorDef = (*TargetDefinitions)[BehaviorIdx];
				const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Configure Behavior Definition")));
				Def->Modify();
				BehaviorDef->Modify();

				FString Error;
				TArray<FString> Warnings;
				if (bHasProps && !NeoLuaProperty::ApplyTable(BehaviorDef, PropsObj.as<sol::table>(), Error, &Warnings))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> %s"), *Error));
					return sol::lua_nil;
				}
				if (bHasStateTree)
				{
					if (!StateTreeObj.is<std::string>())
					{
						Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> state_tree must be an asset path"));
						return sol::lua_nil;
					}
					const FString StateTreePath = NeoLuaStr::ToFString(StateTreeObj.as<std::string>());
					UObject* StateTree = LoadObjectByLuaPath(StateTreePath);
					if (!StateTree)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> could not load state_tree: %s"), *StateTreePath));
						return sol::lua_nil;
					}
					if (!InvokeSingleObjectArgFunction(BehaviorDef, TEXT("SetStateTree"), StateTree, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> %s"), *Error));
						return sol::lua_nil;
					}
				}
				if (bHasBehaviorConfig &&
					!ConfigureInstancedObjectProperty(BehaviorDef, TEXT("GameplayBehaviorConfig"), BehaviorConfigObj.as<sol::table>(), Error, &Warnings))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"behavior_definition\") -> %s"), *Error));
					return sol::lua_nil;
				}

				FinalizeSmartObjectBehaviorDefinitionsChange(Def, BehaviorDefinitionsProp, EPropertyChangeType::ValueSet, SlotIdx, BehaviorIdx);
				Session.Log(FString::Printf(TEXT("[OK] configure(\"behavior_definition\") -> %s index %d"), *Scope, IndexOpt.value()));
				return sol::make_object(Lua, BehaviorDefinitionsToLua(Lua, *TargetDefinitions)[IndexOpt.value()]);
#else
				Session.Log(TEXT("[FAIL] configure(\"behavior_definition\") -> editor-only operation"));
				return sol::lua_nil;
#endif
			}

			if (WhatStr.Equals(TEXT("precondition"), ESearchCase::IgnoreCase) ||
				WhatStr.Equals(TEXT("preconditions"), ESearchCase::IgnoreCase))
			{
#if WITH_EDITOR
				if (Va.size() < 1 || !Va[0].is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] configure(\"precondition\") -> params required: {scope=\"definition\"|\"slot\", slot=1, index=1, ...}"));
					return sol::lua_nil;
				}

				sol::table Params = Va[0].as<sol::table>();
				if (Params.get_or("clear", false))
				{
					FWorldConditionQueryDefinition* QueryDefinition = nullptr;
					FProperty* ChangedProperty = nullptr;
					int32 SlotIdx = INDEX_NONE;
					FString Scope;
					FString Error;
					if (!ResolveWorldConditionQueryScope(Def, Params, QueryDefinition, ChangedProperty, SlotIdx, Scope, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"preconditions\") -> %s"), *Error));
						return sol::lua_nil;
					}

					TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(*QueryDefinition);
					if (!Rows)
					{
						Session.Log(TEXT("[FAIL] configure(\"preconditions\") -> could not access EditableConditions"));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Clear Preconditions")));
					Def->Modify();
					Rows->Reset();
					if (!FinalizeWorldConditionQueryChange(Def, *QueryDefinition, ChangedProperty, EPropertyChangeType::ArrayClear, SlotIdx, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"preconditions\") -> %s"), *Error));
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] configure(\"preconditions\") -> %s cleared"), *Scope));
					return sol::make_object(Lua, true);
				}

				sol::optional<int> IndexOpt = Params.get<sol::optional<int>>("index");
				if (!IndexOpt.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"precondition\") -> index required"));
					return sol::lua_nil;
				}

				FWorldConditionQueryDefinition* QueryDefinition = nullptr;
				FProperty* ChangedProperty = nullptr;
				int32 SlotIdx = INDEX_NONE;
				FString Scope;
				FString Error;
				if (!ResolveWorldConditionQueryScope(Def, Params, QueryDefinition, ChangedProperty, SlotIdx, Scope, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"precondition\") -> %s"), *Error));
					return sol::lua_nil;
				}

				TArray<FWorldConditionEditable>* Rows = GetEditableWorldConditionRows(*QueryDefinition);
				if (!Rows)
				{
					Session.Log(TEXT("[FAIL] configure(\"precondition\") -> could not access EditableConditions"));
					return sol::lua_nil;
				}

				const int32 RowIdx = IndexOpt.value() - 1;
				if (!Rows->IsValidIndex(RowIdx))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"precondition\") -> invalid index (valid: 1..%d)"), Rows->Num()));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("SmartObject: Configure Precondition")));
				Def->Modify();
				if (!ConfigureWorldConditionRowFromLua((*Rows)[RowIdx], Params, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"precondition\") -> %s"), *Error));
					return sol::lua_nil;
				}

				if (!FinalizeWorldConditionQueryChange(Def, *QueryDefinition, ChangedProperty, EPropertyChangeType::ValueSet, SlotIdx, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"precondition\") -> %s"), *Error));
					return sol::lua_nil;
				}

				Session.Log(FString::Printf(TEXT("[OK] configure(\"precondition\") -> %s row %d"), *Scope, IndexOpt.value()));
				return sol::make_object(Lua, WorldConditionRowToLua(Lua, (*Rows)[RowIdx], RowIdx));
#else
				Session.Log(TEXT("[FAIL] configure(\"precondition\") -> editor-only operation"));
				return sol::lua_nil;
#endif
			}

			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> unknown target. Valid: slot, definition, behavior_definition, precondition"), *WhatStr));
			return sol::lua_nil;
		});
	});
}

namespace NSAISmartObjectsExtension
{
	const TArray<FLuaFunctionDoc>& GetSmartObjectsLuaDocs()
	{
		return SmartObjectDocs;
	}

	void BindSmartObjectsLua(sol::state& Lua, FLuaSessionData& Session)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("SmartObjectsModule")))
		{
			Session.Log(TEXT("[WARN] SmartObjects plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
			return;
		}
		BindSmartObject(Lua, Session);
	}
}

#endif
