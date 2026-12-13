#ifndef WITH_NSAI_EQS_INTEGRATION
#define WITH_NSAI_EQS_INTEGRATION 0
#endif
#if WITH_NSAI_EQS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Lua/LuaStr.h"
#include "Tools/NeoStackToolUtils.h"
#include "ScopedTransaction.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryNode.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/EnvQueryContext.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Actor.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ActorBase.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_VectorBase.h"
#include "AIGraph.h"
#include "AIGraphNode.h"
#include "DataProviders/AIDataProvider.h"
#include "EdGraph/EdGraphPin.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "UObject/UnrealType.h"
#include "Modules/ModuleManager.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// HELPERS
// ============================================================================

namespace
{

// --- Enum to string helpers ---

UClass* ResolveClassByName(UClass* BaseClass, const FString& Name);

const char* TestPurposeToString(EEnvTestPurpose::Type P)
{
	switch (P)
	{
	case EEnvTestPurpose::Filter: return "Filter";
	case EEnvTestPurpose::Score: return "Score";
	case EEnvTestPurpose::FilterAndScore: return "FilterAndScore";
	default: return "Unknown";
	}
}

EEnvTestPurpose::Type StringToTestPurpose(const FString& S)
{
	if (S.Equals(TEXT("Filter"), ESearchCase::IgnoreCase)) return EEnvTestPurpose::Filter;
	if (S.Equals(TEXT("Score"), ESearchCase::IgnoreCase)) return EEnvTestPurpose::Score;
	if (S.Equals(TEXT("FilterAndScore"), ESearchCase::IgnoreCase)) return EEnvTestPurpose::FilterAndScore;
	return EEnvTestPurpose::FilterAndScore;
}

const char* FilterTypeToString(EEnvTestFilterType::Type F)
{
	switch (F)
	{
	case EEnvTestFilterType::Minimum: return "Minimum";
	case EEnvTestFilterType::Maximum: return "Maximum";
	case EEnvTestFilterType::Range: return "Range";
	case EEnvTestFilterType::Match: return "Match";
	default: return "Unknown";
	}
}

EEnvTestFilterType::Type StringToFilterType(const FString& S)
{
	if (S.Equals(TEXT("Minimum"), ESearchCase::IgnoreCase)) return EEnvTestFilterType::Minimum;
	if (S.Equals(TEXT("Maximum"), ESearchCase::IgnoreCase)) return EEnvTestFilterType::Maximum;
	if (S.Equals(TEXT("Range"), ESearchCase::IgnoreCase)) return EEnvTestFilterType::Range;
	if (S.Equals(TEXT("Match"), ESearchCase::IgnoreCase)) return EEnvTestFilterType::Match;
	return EEnvTestFilterType::Minimum;
}

const char* ScoringEquationToString(EEnvTestScoreEquation::Type E)
{
	switch (E)
	{
	case EEnvTestScoreEquation::Linear: return "Linear";
	case EEnvTestScoreEquation::Square: return "Square";
	case EEnvTestScoreEquation::InverseLinear: return "InverseLinear";
	case EEnvTestScoreEquation::SquareRoot: return "SquareRoot";
	case EEnvTestScoreEquation::Constant: return "Constant";
	default: return "Unknown";
	}
}

EEnvTestScoreEquation::Type StringToScoringEquation(const FString& S)
{
	if (S.Equals(TEXT("Linear"), ESearchCase::IgnoreCase)) return EEnvTestScoreEquation::Linear;
	if (S.Equals(TEXT("Square"), ESearchCase::IgnoreCase)) return EEnvTestScoreEquation::Square;
	if (S.Equals(TEXT("InverseLinear"), ESearchCase::IgnoreCase)) return EEnvTestScoreEquation::InverseLinear;
	if (S.Equals(TEXT("SquareRoot"), ESearchCase::IgnoreCase)) return EEnvTestScoreEquation::SquareRoot;
	if (S.Equals(TEXT("Constant"), ESearchCase::IgnoreCase)) return EEnvTestScoreEquation::Constant;
	return EEnvTestScoreEquation::Linear;
}

const char* ClampTypeToString(EEnvQueryTestClamping::Type C)
{
	switch (C)
	{
	case EEnvQueryTestClamping::None: return "None";
	case EEnvQueryTestClamping::SpecifiedValue: return "SpecifiedValue";
	case EEnvQueryTestClamping::FilterThreshold: return "FilterThreshold";
	default: return "Unknown";
	}
}

const char* QueryStatusToString(EEnvQueryStatus::Type Status)
{
	switch (Status)
	{
	case EEnvQueryStatus::Processing: return "Processing";
	case EEnvQueryStatus::Success: return "Success";
	case EEnvQueryStatus::Failed: return "Failed";
	case EEnvQueryStatus::Aborted: return "Aborted";
	case EEnvQueryStatus::OwnerLost: return "OwnerLost";
	case EEnvQueryStatus::MissingParam: return "MissingParam";
	default: return "Unknown";
	}
}

const char* TestCostToString(EEnvTestCost::Type Cost)
{
	switch (Cost)
	{
	case EEnvTestCost::Low: return "Low";
	case EEnvTestCost::Medium: return "Medium";
	case EEnvTestCost::High: return "High";
	default: return "Unknown";
	}
}

bool ParseRunMode(const FString& Value, EEnvQueryRunMode::Type& OutMode)
{
	if (Value.Equals(TEXT("AllMatching"), ESearchCase::IgnoreCase) ||
		Value.Equals(TEXT("all"), ESearchCase::IgnoreCase))
	{
		OutMode = EEnvQueryRunMode::AllMatching;
		return true;
	}
	if (Value.Equals(TEXT("SingleResult"), ESearchCase::IgnoreCase) ||
		Value.Equals(TEXT("single"), ESearchCase::IgnoreCase))
	{
		OutMode = EEnvQueryRunMode::SingleResult;
		return true;
	}
	if (Value.Equals(TEXT("RandomBest5Pct"), ESearchCase::IgnoreCase))
	{
		OutMode = EEnvQueryRunMode::RandomBest5Pct;
		return true;
	}
	if (Value.Equals(TEXT("RandomBest25Pct"), ESearchCase::IgnoreCase))
	{
		OutMode = EEnvQueryRunMode::RandomBest25Pct;
		return true;
	}
	return false;
}

sol::table MakeRunFailure(sol::state_view& Lua, const FString& Status, const FString& Error)
{
	sol::table Result = Lua.create_table();
	Result["ok"] = false;
	Result["status"] = TCHAR_TO_UTF8(*Status);
	Result["error"] = TCHAR_TO_UTF8(*Error);
	return Result;
}

sol::table MakeVectorTable(sol::state_view& Lua, const FVector& Value)
{
	sol::table Result = Lua.create_table();
	Result["x"] = Value.X;
	Result["y"] = Value.Y;
	Result["z"] = Value.Z;
	return Result;
}

AActor* ResolveUniqueActor(
	UWorld* World,
	const FString& Selector,
	FString& OutError)
{
	if (!World || Selector.IsEmpty())
	{
		OutError = TEXT("actor selector must be a non-empty string");
		return nullptr;
	}

	TArray<AActor*> Matches;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor)
		{
			continue;
		}

		const bool bExactPath = Actor->GetPathName().Equals(Selector, ESearchCase::CaseSensitive);
		const bool bNameOrLabel =
			Actor->GetName().Equals(Selector, ESearchCase::IgnoreCase) ||
			Actor->GetActorLabel().Equals(Selector, ESearchCase::IgnoreCase);
		if (bExactPath || bNameOrLabel)
		{
			Matches.Add(Actor);
		}
	}

	if (Matches.Num() == 1)
	{
		return Matches[0];
	}
	if (Matches.IsEmpty())
	{
		OutError = FString::Printf(TEXT("actor '%s' was not found in world '%s'"),
			*Selector, *World->GetPathName());
		return nullptr;
	}

	TArray<FString> CandidatePaths;
	for (const AActor* Actor : Matches)
	{
		CandidatePaths.Add(Actor->GetPathName());
	}
	CandidatePaths.Sort();
	OutError = FString::Printf(
		TEXT("actor selector '%s' is ambiguous (%d matches): %s"),
		*Selector,
		CandidatePaths.Num(),
		*FString::Join(CandidatePaths, TEXT(", ")));
	return nullptr;
}

UClass* ResolveContextClass(const FString& ClassSpec)
{
	if (ClassSpec.IsEmpty())
	{
		return nullptr;
	}

	auto Accept = [](UClass* Class) -> UClass*
	{
		return Class && Class->IsChildOf(UEnvQueryContext::StaticClass())
			? Class
			: nullptr;
	};

	if (UClass* Class = Accept(NeoLuaAsset::Resolve<UClass>(ClassSpec)))
	{
		return Class;
	}
	if (UClass* Class = Accept(FindObject<UClass>(nullptr, *ClassSpec)))
	{
		return Class;
	}
	if (UClass* Class = Accept(StaticLoadClass(
		UEnvQueryContext::StaticClass(),
		nullptr,
		*ClassSpec)))
	{
		return Class;
	}

	if (ClassSpec.StartsWith(TEXT("/Game/")))
	{
		FString GeneratedClassPath = ClassSpec;
		if (!GeneratedClassPath.Contains(TEXT(".")))
		{
			const FString AssetName = FPackageName::GetLongPackageAssetName(GeneratedClassPath);
			GeneratedClassPath += FString::Printf(TEXT(".%s_C"), *AssetName);
		}
		else if (!GeneratedClassPath.EndsWith(TEXT("_C")))
		{
			GeneratedClassPath += TEXT("_C");
		}

		if (UClass* Class = Accept(StaticLoadClass(
			UEnvQueryContext::StaticClass(),
			nullptr,
			*GeneratedClassPath)))
		{
			return Class;
		}
	}

	return ResolveClassByName(UEnvQueryContext::StaticClass(), ClassSpec);
}

struct FEQSContextOverride
{
	UClass* ContextClass = nullptr;
	AActor* Actor = nullptr;
};

sol::table BuildRunResult(
	sol::state_view& Lua,
	const TSharedPtr<FEnvQueryInstance>& Instance,
	UWorld* World,
	AActor* Querier,
	int32 PIEInstance,
	int32 MaxItems,
	int32 ContextOverrideCount)
{
	sol::table Result = Lua.create_table();
	Result["ok"] = Instance.IsValid() && Instance->IsSuccessful();
	Result["status"] = Instance.IsValid()
		? QueryStatusToString(Instance->GetRawStatus())
		: "Invalid";
	Result["world_type"] = World && World->WorldType == EWorldType::PIE ? "pie" : "editor";
	Result["world"] = World ? TCHAR_TO_UTF8(*World->GetPathName()) : "";
	if (PIEInstance != INDEX_NONE)
	{
		Result["pie_instance"] = PIEInstance;
	}
	Result["querier_name"] = Querier ? TCHAR_TO_UTF8(*Querier->GetName()) : "";
	Result["querier_label"] = Querier ? TCHAR_TO_UTF8(*Querier->GetActorLabel()) : "";
	Result["querier_path"] = Querier ? TCHAR_TO_UTF8(*Querier->GetPathName()) : "";
	Result["context_override_count"] = ContextOverrideCount;

	if (!Instance.IsValid())
	{
		Result["error"] = "query instance could not be created";
		return Result;
	}

	Result["query_id"] = Instance->QueryID;
	Result["query_name"] = TCHAR_TO_UTF8(*Instance->QueryName);
	Result["option_index"] = Instance->OptionIndex;
	Result["item_type"] = Instance->ItemType
		? TCHAR_TO_UTF8(*Instance->ItemType->GetPathName())
		: "";
	Result["total_execution_ms"] = Instance->TotalExecutionTime * 1000.0;

	const FEnvQueryOptionInstance* RuntimeOption =
		Instance->Options.IsValidIndex(Instance->OptionIndex)
			? &Instance->Options[Instance->OptionIndex]
			: nullptr;
	Result["source_option_index"] = RuntimeOption ? RuntimeOption->SourceOptionIndex : INDEX_NONE;

	sol::table Tests = Lua.create_table();
	if (RuntimeOption)
	{
		for (int32 TestIndex = 0; TestIndex < RuntimeOption->Tests.Num(); ++TestIndex)
		{
			const UEnvQueryTest* Test = RuntimeOption->Tests[TestIndex];
			if (!Test)
			{
				continue;
			}
			sol::table Entry = Lua.create_table();
			Entry["runtime_index"] = TestIndex;
			Entry["source_order"] = Test->TestOrder;
			Entry["class"] = TCHAR_TO_UTF8(*Test->GetClass()->GetPathName());
			Entry["title"] = TCHAR_TO_UTF8(*Test->GetDescriptionTitle().ToString());
			Entry["details"] = TCHAR_TO_UTF8(*Test->GetDescriptionDetails().ToString());
			Entry["purpose"] = TestPurposeToString(Test->TestPurpose);
			Entry["cost"] = TestCostToString(Test->Cost);
			Tests[TestIndex + 1] = Entry;
		}
	}
	Result["tests"] = Tests;
	Result["test_count"] = RuntimeOption ? RuntimeOption->Tests.Num() : 0;

	const TArray<FEnvQueryItem>* SourceItems = &Instance->Items;
	const TArray<uint8>* SourceRawData = &Instance->RawData;
#if USE_EQS_DEBUGGER
	const bool bHasDebugItems =
		Instance->DebugData.DebugItems.Num() > 0 &&
		Instance->DebugData.RawData.Num() > 0;
	if (bHasDebugItems)
	{
		SourceItems = &Instance->DebugData.DebugItems;
		SourceRawData = &Instance->DebugData.RawData;
	}
	Result["debug_data_available"] = bHasDebugItems;
#else
	Result["debug_data_available"] = false;
#endif

	TMap<int32, int32> FinalRankByOffset;
	TMap<int32, float> FinalScoreByOffset;
	for (int32 Rank = 0; Rank < Instance->NumValidItems && Rank < Instance->Items.Num(); ++Rank)
	{
		FinalRankByOffset.Add(Instance->Items[Rank].DataOffset, Rank);
		FinalScoreByOffset.Add(Instance->Items[Rank].DataOffset, Instance->Items[Rank].Score);
	}

	TMap<int32, int32> SourceIndexByOffset;
	for (int32 SourceIndex = 0; SourceIndex < SourceItems->Num(); ++SourceIndex)
	{
		SourceIndexByOffset.Add((*SourceItems)[SourceIndex].DataOffset, SourceIndex);
	}

	TArray<int32> OrderedSourceIndices;
	TSet<int32> AddedSourceIndices;
	for (const FEnvQueryItem& FinalItem : Instance->Items)
	{
		if (const int32* SourceIndex = SourceIndexByOffset.Find(FinalItem.DataOffset))
		{
			OrderedSourceIndices.Add(*SourceIndex);
			AddedSourceIndices.Add(*SourceIndex);
		}
	}
	for (int32 SourceIndex = 0; SourceIndex < SourceItems->Num(); ++SourceIndex)
	{
		if (!AddedSourceIndices.Contains(SourceIndex))
		{
			OrderedSourceIndices.Add(SourceIndex);
		}
	}

	UEnvQueryItemType_VectorBase* VectorType =
		Instance->ItemType &&
		Instance->ItemType->IsChildOf(UEnvQueryItemType_VectorBase::StaticClass())
			? Instance->ItemType->GetDefaultObject<UEnvQueryItemType_VectorBase>()
			: nullptr;
	UEnvQueryItemType_ActorBase* ActorType =
		Instance->ItemType &&
		Instance->ItemType->IsChildOf(UEnvQueryItemType_ActorBase::StaticClass())
			? Instance->ItemType->GetDefaultObject<UEnvQueryItemType_ActorBase>()
			: nullptr;

	sol::table Items = Lua.create_table();
	sol::table RejectionCounts = Lua.create_table();
	int32 SerializedCount = 0;
	for (const int32 SourceIndex : OrderedSourceIndices)
	{
		if (SerializedCount >= MaxItems || !SourceItems->IsValidIndex(SourceIndex))
		{
			break;
		}

		const FEnvQueryItem& Item = (*SourceItems)[SourceIndex];
		const int32* FinalRank = FinalRankByOffset.Find(Item.DataOffset);
		const float* FinalScore = FinalScoreByOffset.Find(Item.DataOffset);
		const bool bValid = FinalRank != nullptr;

		sol::table Entry = Lua.create_table();
		Entry["source_index"] = SourceIndex;
		Entry["valid"] = bValid;
		Entry["raw_total_score"] = Item.Score;
		if (FinalRank && FinalScore)
		{
			Entry["rank"] = *FinalRank;
			Entry["normalized_score"] = *FinalScore;
		}

		if (Item.DataOffset >= 0 && SourceRawData->IsValidIndex(Item.DataOffset))
		{
			const uint8* RawItemData = SourceRawData->GetData() + Item.DataOffset;
			if (VectorType)
			{
				Entry["location"] = MakeVectorTable(Lua, VectorType->GetItemLocation(RawItemData));
				const FRotator Rotation = VectorType->GetItemRotation(RawItemData);
				sol::table RotationTable = Lua.create_table();
				RotationTable["pitch"] = Rotation.Pitch;
				RotationTable["yaw"] = Rotation.Yaw;
				RotationTable["roll"] = Rotation.Roll;
				Entry["rotation"] = RotationTable;
			}
			if (ActorType)
			{
				if (AActor* ItemActor = ActorType->GetActor(RawItemData))
				{
					Entry["actor_name"] = TCHAR_TO_UTF8(*ItemActor->GetName());
					Entry["actor_label"] = TCHAR_TO_UTF8(*ItemActor->GetActorLabel());
					Entry["actor_path"] = TCHAR_TO_UTF8(*ItemActor->GetPathName());
					Entry["actor_class"] = TCHAR_TO_UTF8(*ItemActor->GetClass()->GetPathName());
				}
			}
		}

#if USE_EQS_DEBUGGER
		if (Instance->DebugData.DebugItemDetails.IsValidIndex(SourceIndex))
		{
			const FEnvQueryItemDetails& Details =
				Instance->DebugData.DebugItemDetails[SourceIndex];
			sol::table RawTestResults = Lua.create_table();
			for (int32 TestIndex = 0; TestIndex < Details.TestResults.Num(); ++TestIndex)
			{
				RawTestResults[TestIndex + 1] = Details.TestResults[TestIndex];
			}
			Entry["test_results"] = RawTestResults;

			sol::table WeightedScores = Lua.create_table();
			for (int32 TestIndex = 0; TestIndex < Details.TestWeightedScores.Num(); ++TestIndex)
			{
				WeightedScores[TestIndex + 1] = Details.TestWeightedScores[TestIndex];
			}
			Entry["weighted_scores"] = WeightedScores;

			if (Details.FailedTestIndex != INDEX_NONE)
			{
				Entry["failed_test_index"] = Details.FailedTestIndex;
				Entry["failed_description"] = TCHAR_TO_UTF8(*Details.FailedDescription);
				const int32 ExistingCount =
					RejectionCounts.get_or(Details.FailedTestIndex + 1, 0);
				RejectionCounts[Details.FailedTestIndex + 1] = ExistingCount + 1;
			}
		}
#endif

		Items[++SerializedCount] = Entry;
		if (bValid && *FinalRank == 0)
		{
			Result["selected"] = Entry;
		}
	}

	Result["items"] = Items;
	Result["rejection_counts"] = RejectionCounts;
	Result["generated_count"] = SourceItems->Num();
	Result["valid_count"] = Instance->NumValidItems;
	Result["rejected_count"] = FMath::Max(0, SourceItems->Num() - Instance->NumValidItems);
	Result["serialized_count"] = SerializedCount;
	Result["truncated"] = SourceItems->Num() > SerializedCount;
	return Result;
}

// --- Resolve a class by name from derived classes ---

UClass* ResolveClassByName(UClass* BaseClass, const FString& Name)
{
	if (!BaseClass) return nullptr;

	TArray<UClass*> DerivedClasses;
	GetDerivedClasses(BaseClass, DerivedClasses);
	for (UClass* Cls : DerivedClasses)
	{
		if (Cls->HasAnyClassFlags(CLASS_Abstract)) continue;
		if (Cls->GetName().Equals(Name, ESearchCase::IgnoreCase) ||
			Cls->GetName().Replace(TEXT("EnvQueryGenerator_"), TEXT("")).Equals(Name, ESearchCase::IgnoreCase) ||
			Cls->GetName().Replace(TEXT("EnvQueryTest_"), TEXT("")).Equals(Name, ESearchCase::IgnoreCase))
		{
			return Cls;
		}
	}
	return nullptr;
}

// --- Get editable properties on a subclass (skipping base class props) ---

sol::table GetEditableProperties(UObject* Obj, UClass* BaseClass, sol::state_view& Lua)
{
	sol::table Props = Lua.create_table();
	if (!Obj) return Props;

	int32 Idx = 1;
	for (TFieldIterator<FProperty> PropIt(Obj->GetClass()); PropIt; ++PropIt)
	{
		FProperty* Property = *PropIt;
		if (!Property->HasAnyPropertyFlags(CPF_Edit)) continue;
		if (Property->HasAnyPropertyFlags(CPF_Deprecated)) continue;
		if (BaseClass && Property->GetOwnerClass() == BaseClass) continue;
		if (Property->IsA<FDelegateProperty>() || Property->IsA<FMulticastDelegateProperty>()) continue;

		const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Obj);
		if (!ValuePtr) continue;

		sol::table PropEntry = Lua.create_table();
		PropEntry["name"] = TCHAR_TO_UTF8(*Property->GetName());

		// FAIDataProvider*Value — extract DefaultValue
		if (FStructProperty* StructProp = CastField<FStructProperty>(Property))
		{
			if (StructProp->Struct)
			{
				FString StructName = StructProp->Struct->GetName();
				if (StructName == TEXT("AIDataProviderFloatValue") ||
					StructName == TEXT("AIDataProviderIntValue") ||
					StructName == TEXT("AIDataProviderBoolValue"))
				{
					FProperty* DefaultProp = StructProp->Struct->FindPropertyByName(TEXT("DefaultValue"));
					if (DefaultProp)
					{
						void* DefaultPtr = DefaultProp->ContainerPtrToValuePtr<void>(const_cast<void*>(ValuePtr));
						if (DefaultPtr)
						{
							FString DefaultStr;
							DefaultProp->ExportTextItem_Direct(DefaultStr, DefaultPtr, nullptr, nullptr, PPF_None);
							PropEntry["type"] = TCHAR_TO_UTF8(*StructName);
							PropEntry["value"] = TCHAR_TO_UTF8(*DefaultStr);
							Props[Idx++] = PropEntry;
							continue;
						}
					}
				}
			}
		}

		// Enum
		if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
		{
			if (UEnum* Enum = EnumProp->GetEnum())
			{
				FNumericProperty* UnderlyingProp = EnumProp->GetUnderlyingProperty();
				int64 EnumValue = UnderlyingProp->GetSignedIntPropertyValue(
					EnumProp->ContainerPtrToValuePtr<void>(Obj));
				FString ValueName = Enum->GetNameStringByValue(EnumValue);
				PropEntry["type"] = "Enum";
				PropEntry["value"] = TCHAR_TO_UTF8(*ValueName);
				Props[Idx++] = PropEntry;
				continue;
			}
		}

		// TEnumAsByte
		if (FByteProperty* ByteProp = CastField<FByteProperty>(Property))
		{
			if (UEnum* Enum = ByteProp->GetIntPropertyEnum())
			{
				uint8 ByteValue = ByteProp->GetPropertyValue_InContainer(Obj);
				FString ValueName = Enum->GetNameStringByValue(ByteValue);
				PropEntry["type"] = "Enum";
				PropEntry["value"] = TCHAR_TO_UTF8(*ValueName);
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

// --- Set a property by name via reflection ---

bool SetPropertyByReflection(
	UObject* Obj,
	const FString& PropName,
	const FString& Value,
	FString& OutError)
{
	if (!Obj)
	{
		OutError = TEXT("null EQS node");
		return false;
	}

	FProperty* Prop = NeoLuaProperty::FindPropertyByName(Obj->GetClass(), PropName);
	if (!Prop)
	{
		OutError = FString::Printf(TEXT("property '%s' was not found"), *PropName);
		return false;
	}
	if (Prop->HasAnyPropertyFlags(CPF_EditConst))
	{
		OutError = FString::Printf(TEXT("property '%s' is read-only"), *Prop->GetName());
		return false;
	}

	// Handle FAIDataProvider*Value structs — set the DefaultValue inside
	if (FStructProperty* StructProp = CastField<FStructProperty>(Prop))
	{
		if (StructProp->Struct)
		{
			FString StructName = StructProp->Struct->GetName();
			if (StructName == TEXT("AIDataProviderFloatValue") ||
				StructName == TEXT("AIDataProviderIntValue") ||
				StructName == TEXT("AIDataProviderBoolValue"))
			{
				void* StructPtr = Prop->ContainerPtrToValuePtr<void>(Obj);
				FProperty* DefaultProp = StructProp->Struct->FindPropertyByName(TEXT("DefaultValue"));
				if (DefaultProp && StructPtr)
				{
					void* DefaultPtr = DefaultProp->ContainerPtrToValuePtr<void>(StructPtr);
					if (DefaultPtr)
					{
						NeoLuaProperty::FPropertyValueInput Input;
						Input.StringValue = Value;
						Input.bIsString = true;
						return NeoLuaProperty::SetPropertyValue(
							DefaultProp,
							DefaultPtr,
							nullptr,
							Input,
							OutError);
					}
				}
			}
		}
	}

	void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Obj);
	if (!ValuePtr)
	{
		OutError = FString::Printf(TEXT("property '%s' has no writable storage"), *Prop->GetName());
		return false;
	}
	NeoLuaProperty::FPropertyValueInput Input;
	Input.StringValue = Value;
	Input.bIsString = true;

	// EQS generators and tests are edit-inline native subobjects owned by the query
	// option. Their authoring properties are intentionally protected C++ members,
	// so PropertyAccessUtil's public-object access check rejects them even though
	// the properties are CPF_Edit and the EQS details panel edits them normally.
	// Materialize into scratch and commit to the nested property storage, then let
	// the caller issue the node/query PostEditChange lifecycle notifications.
	return NeoLuaProperty::SetPropertyValue(
		Prop,
		ValuePtr,
		nullptr,
		Input,
		OutError);
}

FString GetClassTooltipDescription(UClass* Cls)
{
#if WITH_EDITOR
	return Cls ? Cls->GetMetaData(TEXT("ToolTip")) : FString();
#else
	(void)Cls;
	return FString();
#endif
}

void NotifyPostEditChange(UObject* Obj, FProperty* ChangedProperty = nullptr)
{
#if WITH_EDITOR
	FPropertyChangedEvent PCE(ChangedProperty, EPropertyChangeType::ValueSet);
	Obj->PostEditChangeProperty(PCE);
#else
	(void)Obj;
	(void)ChangedProperty;
#endif
}

void InitializeEQSNode(UEnvQueryNode* Node)
{
	if (!Node)
	{
		return;
	}

	Node->UpdateNodeVersion();
	Node->SetFlags(RF_Transactional);

	if (UEnvQueryTest* Test = Cast<UEnvQueryTest>(Node))
	{
		Test->UpdatePreviewData();
	}
}

// Sync the editor graph if the EQS editor is open
// Uses UAIGraph::Initialize() (virtual, AIGRAPH_API exported) which dispatches
// to UEnvironmentQueryGraph::Initialize() -> SpawnMissingNodes + CalculateAllWeights
void SyncEditorGraph(UEnvQuery* Query)
{
#if WITH_EDITORONLY_DATA
	if (Query && Query->EdGraph)
	{
		if (UAIGraph* AIGraph = Cast<UAIGraph>(Query->EdGraph))
		{
			AIGraph->Initialize();
		}
	}
#else
	(void)Query;
#endif
}

UAIGraph* GetEQSGraph(UEnvQuery* Query)
{
#if WITH_EDITORONLY_DATA
	return Query ? Cast<UAIGraph>(Query->EdGraph) : nullptr;
#else
	(void)Query;
	return nullptr;
#endif
}

UAIGraphNode* FindGraphNodeForInstance(UAIGraph* Graph, UObject* Instance)
{
	if (!Graph || !Instance)
	{
		return nullptr;
	}

	for (const TObjectPtr<UEdGraphNode>& EdNode : Graph->Nodes)
	{
		UAIGraphNode* AINode = Cast<UAIGraphNode>(EdNode.Get());
		if (AINode && AINode->NodeInstance == Instance)
		{
			return AINode;
		}
	}

	return nullptr;
}

UAIGraphNode* FindSubNodeForInstance(UAIGraphNode* ParentNode, UObject* Instance)
{
	if (!ParentNode || !Instance)
	{
		return nullptr;
	}

	for (const TObjectPtr<UAIGraphNode>& SubNode : ParentNode->SubNodes)
	{
		if (SubNode && SubNode->NodeInstance == Instance)
		{
			return SubNode.Get();
		}
	}

	return nullptr;
}

bool FinishGraphMutation(UEnvQuery* Query, UAIGraph* Graph)
{
	if (!Query || !Graph)
	{
		return false;
	}

	Graph->UpdateAsset();
	Graph->NotifyGraphChanged();
	NotifyPostEditChange(Query);
	Query->MarkPackageDirty();
	return true;
}

bool RemoveGraphOption(UEnvQuery* Query, int32 OptionIndex, FLuaSessionData& Session)
{
	UAIGraph* Graph = GetEQSGraph(Query);
	if (!Graph)
	{
		return false;
	}

	SyncEditorGraph(Query);
	TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
	if (!Options.IsValidIndex(OptionIndex))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"option\") -> index %d out of range after graph sync"), OptionIndex));
		return false;
	}

	UEnvQueryOption* Option = Options[OptionIndex];
	UAIGraphNode* OptionNode = FindGraphNodeForInstance(Graph, Option);
	if (!OptionNode)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"option\") -> editor graph node for option %d was not found"), OptionIndex));
		return false;
	}

	Graph->Modify();
	OptionNode->Modify();
	OptionNode->DestroyNode();
	return FinishGraphMutation(Query, Graph);
}

bool RemoveGraphTest(UEnvQuery* Query, int32 OptionIndex, int32 TestIndex, FLuaSessionData& Session)
{
	UAIGraph* Graph = GetEQSGraph(Query);
	if (!Graph)
	{
		return false;
	}

	SyncEditorGraph(Query);
	TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
	if (!Options.IsValidIndex(OptionIndex))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> option %d out of range after graph sync"), OptionIndex));
		return false;
	}

	UEnvQueryOption* Option = Options[OptionIndex];
	if (!Option || !Option->Tests.IsValidIndex(TestIndex))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> test %d was not found after graph sync"), TestIndex));
		return false;
	}

	UAIGraphNode* OptionNode = FindGraphNodeForInstance(Graph, Option);
	UAIGraphNode* TestNode = OptionNode ? FindSubNodeForInstance(OptionNode, Option->Tests[TestIndex]) : nullptr;
	if (!TestNode)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> editor graph subnode for option %d test %d was not found"), OptionIndex, TestIndex));
		return false;
	}

	Graph->Modify();
	OptionNode->Modify();
	TestNode->Modify();
	TestNode->DestroyNode();
	return FinishGraphMutation(Query, Graph);
}

bool ReorderGraphOption(UEnvQuery* Query, int32 From, int32 To, FLuaSessionData& Session)
{
	UAIGraph* Graph = GetEQSGraph(Query);
	if (!Graph)
	{
		return false;
	}

	SyncEditorGraph(Query);
	TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
	if (!Options.IsValidIndex(From) || !Options.IsValidIndex(To))
	{
		Session.Log(TEXT("[FAIL] reorder(\"option\") -> indices out of range after graph sync"));
		return false;
	}

	TArray<TObjectPtr<UEnvQueryOption>> DesiredOptions = Options;
	TObjectPtr<UEnvQueryOption> MovedOption = DesiredOptions[From];
	DesiredOptions.RemoveAt(From);
	DesiredOptions.Insert(MovedOption, To);

	TArray<UAIGraphNode*> OrderedNodes;
	OrderedNodes.Reserve(DesiredOptions.Num());
	for (const TObjectPtr<UEnvQueryOption>& Option : DesiredOptions)
	{
		UAIGraphNode* OptionNode = FindGraphNodeForInstance(Graph, Option.Get());
		if (!OptionNode)
		{
			Session.Log(TEXT("[FAIL] reorder(\"option\") -> editor graph node was not found for an option"));
			return false;
		}
		OrderedNodes.Add(OptionNode);
	}

	int32 BaseX = 0;
	if (OrderedNodes.Num() > 0)
	{
		BaseX = OrderedNodes[0]->NodePosX;
		for (UAIGraphNode* OptionNode : OrderedNodes)
		{
			BaseX = FMath::Min(BaseX, OptionNode->NodePosX);
		}
	}

	Graph->Modify();
	constexpr int32 OptionSpacing = 300;
	for (int32 Index = 0; Index < OrderedNodes.Num(); ++Index)
	{
		OrderedNodes[Index]->Modify();
		OrderedNodes[Index]->NodePosX = BaseX + (Index * OptionSpacing);
	}

	return FinishGraphMutation(Query, Graph);
}

bool ReorderGraphTest(UEnvQuery* Query, int32 OptionIndex, int32 From, int32 To, FLuaSessionData& Session)
{
	UAIGraph* Graph = GetEQSGraph(Query);
	if (!Graph)
	{
		return false;
	}

	SyncEditorGraph(Query);
	TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
	if (!Options.IsValidIndex(OptionIndex))
	{
		Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"test\") -> option %d out of range after graph sync"), OptionIndex));
		return false;
	}

	UEnvQueryOption* Option = Options[OptionIndex];
	if (!Option || !Option->Tests.IsValidIndex(From) || !Option->Tests.IsValidIndex(To))
	{
		Session.Log(TEXT("[FAIL] reorder(\"test\") -> indices out of range after graph sync"));
		return false;
	}

	UAIGraphNode* OptionNode = FindGraphNodeForInstance(Graph, Option);
	if (!OptionNode)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"test\") -> editor graph node for option %d was not found"), OptionIndex));
		return false;
	}

	TArray<TObjectPtr<UEnvQueryTest>> DesiredTests = Option->Tests;
	TObjectPtr<UEnvQueryTest> MovedTest = DesiredTests[From];
	DesiredTests.RemoveAt(From);
	DesiredTests.Insert(MovedTest, To);

	TArray<TObjectPtr<UAIGraphNode>> RemainingSubNodes = OptionNode->SubNodes;
	TArray<TObjectPtr<UAIGraphNode>> OrderedSubNodes;
	OrderedSubNodes.Reserve(OptionNode->SubNodes.Num());
	for (const TObjectPtr<UEnvQueryTest>& Test : DesiredTests)
	{
		UAIGraphNode* TestNode = FindSubNodeForInstance(OptionNode, Test.Get());
		if (!TestNode)
		{
			Session.Log(TEXT("[FAIL] reorder(\"test\") -> editor graph subnode was not found for a test"));
			return false;
		}
		OrderedSubNodes.Add(TestNode);
		RemainingSubNodes.RemoveSingle(TestNode);
	}

	for (const TObjectPtr<UAIGraphNode>& RemainingSubNode : RemainingSubNodes)
	{
		if (RemainingSubNode)
		{
			OrderedSubNodes.Add(RemainingSubNode);
		}
	}

	Graph->Modify();
	OptionNode->Modify();
	OptionNode->SubNodes = MoveTemp(OrderedSubNodes);
	for (const TObjectPtr<UAIGraphNode>& SubNode : OptionNode->SubNodes)
	{
		if (SubNode)
		{
			SubNode->Modify();
			SubNode->ParentNode = OptionNode;
		}
	}

	return FinishGraphMutation(Query, Graph);
}

} // anonymous namespace

// ============================================================================
// BINDING
// ============================================================================

static TArray<FLuaFunctionDoc> EQSDocs = {};

static void BindEQS(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("_enrich_eqs", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UEnvQuery* Query = NeoLuaAsset::Resolve<UEnvQuery>(FPath);
		if (!Query) return;

		// ---- help text ----
		AssetObj["_help_text"] =
			"Element types for add/remove/list/configure:\n"
			"  option        — EQS query option (generator + tests)\n"
			"  test          — test within an option\n"
			"\n"
			"add(type, params):\n"
			"  add(\"option\", {generator=\"SimpleGrid\"})  — add option with generator\n"
			"  add(\"test\", {option=0, type=\"Distance\"})  — add test to option (0-based)\n"
			"\n"
			"remove(type, id):\n"
			"  remove(\"option\", 0)                      — remove option by 0-based index\n"
			"  remove(\"test\", {option=0, index=1})       — remove test by 0-based indices\n"
			"\n"
			"list(type, params?):\n"
			"  list(\"options\")                            — all options with generators\n"
			"  list(\"tests\", {option=0})                  — tests for an option\n"
			"  list(\"generators\")                         — available generator classes\n"
			"  list(\"test_types\")                         — available test classes\n"
			"  list(\"contexts\")                           — available query context classes\n"
			"  list(\"params\")                             — named query parameters\n"
			"\n"
			"configure(type, params):\n"
			"  configure(\"test\", {option=0, index=0, purpose=\"Score\", scoring_equation=\"Linear\",\n"
			"            normalization_type=\"Absolute\", reference_value=100.0, define_reference_value=true,\n"
			"            multi_context_filter_op=\"AllPass\", multi_context_score_op=\"AverageScore\"})\n"
			"  configure(\"generator\", {option=0, property_name=\"value\"})\n"
			"  configure(\"option\", {index=0, generator=\"ActorsOfClass\"}) — replace generator\n"
			"\n"
			"Action methods:\n"
			"  info()                                    — summary of query options and tests\n"
			"  run({world=\"pie\", pie_instance=0, querier=\"Guard\", run_mode=\"AllMatching\",\n"
			"       named_params={Radius=1200.0},\n"
			"       context_overrides={{context=\"/Game/AI/BP_ThreatContext\", actor=\"Threat\"}},\n"
			"       max_items=256})                        — execute native EQS and return ranked/rejected evidence\n"
			"  reorder(\"option\", {from=0, to=2})         — move option to new position\n"
			"  reorder(\"test\", {option=0, from=1, to=0}) — move test within option\n"
			"  duplicate(\"option\", 0)                    — duplicate option with all tests\n";

		// ================================================================
		// info()
		// ================================================================
		AssetObj.set_function("info", [Query, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			sol::table Result = Lua.create_table();

			Result["name"] = TCHAR_TO_UTF8(*Query->GetQueryName().ToString());
			Result["path"] = TCHAR_TO_UTF8(*Query->GetPathName());

			const TArray<UEnvQueryOption*>& Options = Query->GetOptions();
			Result["option_count"] = static_cast<int>(Options.Num());

			int32 TotalTests = 0;
			sol::table OptionsTable = Lua.create_table();

			for (int32 i = 0; i < Options.Num(); i++)
			{
				const UEnvQueryOption* Option = Options[i];
				if (!Option) continue;

				sol::table OptEntry = Lua.create_table();
				OptEntry["index"] = i;

				if (Option->Generator)
				{
					OptEntry["generator_class"] = TCHAR_TO_UTF8(*Option->Generator->GetClass()->GetName());
					OptEntry["generator_title"] = TCHAR_TO_UTF8(*Option->Generator->GetDescriptionTitle().ToString());
					OptEntry["item_type"] = Option->Generator->ItemType
						? TCHAR_TO_UTF8(*Option->Generator->ItemType->GetName())
						: "None";
				}
				else
				{
					OptEntry["generator_class"] = "None";
					OptEntry["generator_title"] = "None";
					OptEntry["item_type"] = "None";
				}

				OptEntry["test_count"] = static_cast<int>(Option->Tests.Num());
				TotalTests += Option->Tests.Num();
				OptionsTable[i + 1] = OptEntry;
			}

			Result["total_tests"] = TotalTests;
			Result["options"] = OptionsTable;

			Session.Log(FString::Printf(TEXT("[OK] info() -> %s, %d options, %d tests"),
				*Query->GetQueryName().ToString(), Options.Num(), TotalTests));
			return Result;
		});

		// ================================================================
		// run(opts) — synchronous native EQS diagnostic execution
		// ================================================================
		AssetObj.set_function("run", [Query, &Session](
			sol::table /*self*/,
			sol::optional<sol::table> OptionsOpt,
			sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			if (!OptionsOpt.has_value())
			{
				return MakeRunFailure(
					Lua,
					TEXT("invalid_options"),
					TEXT("run(opts) requires an options table."));
			}

			const sol::table Options = OptionsOpt.value();

			FString WorldMode = TEXT("pie");
			const sol::object WorldObject = Options["world"];
			if (WorldObject.valid() && WorldObject != sol::lua_nil)
			{
				if (!WorldObject.is<std::string>())
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_world"),
						TEXT("world must be 'pie' or 'editor'."));
				}
				WorldMode = NeoLuaStr::ToFString(WorldObject.as<std::string>());
			}

			TOptional<int32> RequestedPIEInstance;
			const sol::object PIEObject = Options["pie_instance"];
			if (PIEObject.valid() && PIEObject != sol::lua_nil)
			{
				double Value = 0.0;
				if (PIEObject.is<int>())
				{
					Value = static_cast<double>(PIEObject.as<int>());
				}
				else if (PIEObject.is<double>())
				{
					Value = PIEObject.as<double>();
				}
				else
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_pie_instance"),
						TEXT("pie_instance must be a non-negative integer."));
				}

				if (!FMath::IsFinite(Value)
					|| Value != FMath::TruncToDouble(Value)
					|| Value < 0.0
					|| Value > static_cast<double>(MAX_int32))
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_pie_instance"),
						TEXT("pie_instance must be a non-negative integer."));
				}
				RequestedPIEInstance = static_cast<int32>(Value);
			}

			UWorld* World = nullptr;
			if (WorldMode.Equals(TEXT("pie"), ESearchCase::IgnoreCase))
			{
				World = UE::NeoStack::Playtest::ResolvePIEWorld(RequestedPIEInstance);
				if (!World)
				{
					const FString Error = RequestedPIEInstance.IsSet()
						? FString::Printf(
							TEXT("No active PIE world found for pie_instance %d."),
							RequestedPIEInstance.GetValue())
						: TEXT("No active Play In Editor world. Call playtest_start() first.");
					return MakeRunFailure(Lua, TEXT("world_not_found"), Error);
				}
			}
			else if (WorldMode.Equals(TEXT("editor"), ESearchCase::IgnoreCase))
			{
				if (RequestedPIEInstance.IsSet())
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_pie_instance"),
						TEXT("pie_instance is only valid when world='pie'."));
				}
				World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!World)
				{
					return MakeRunFailure(
						Lua,
						TEXT("world_not_found"),
						TEXT("No active editor world was found."));
				}
			}
			else
			{
				return MakeRunFailure(
					Lua,
					TEXT("invalid_world"),
					FString::Printf(
						TEXT("Unsupported world '%s'; expected 'pie' or 'editor'."),
						*WorldMode));
			}

			const sol::object QuerierObject = Options["querier"];
			if (!QuerierObject.valid()
				|| QuerierObject == sol::lua_nil
				|| !QuerierObject.is<std::string>())
			{
				return MakeRunFailure(
					Lua,
					TEXT("invalid_querier"),
					TEXT("querier must be a non-empty actor name, label, or exact path."));
			}

			const FString QuerierSelector =
				NeoLuaStr::ToFString(QuerierObject.as<std::string>());
			FString ActorError;
			AActor* Querier = ResolveUniqueActor(World, QuerierSelector, ActorError);
			if (!Querier)
			{
				return MakeRunFailure(Lua, TEXT("querier_not_found"), ActorError);
			}

			EEnvQueryRunMode::Type RunMode = EEnvQueryRunMode::AllMatching;
			const sol::object RunModeObject = Options["run_mode"];
			if (RunModeObject.valid() && RunModeObject != sol::lua_nil)
			{
				if (!RunModeObject.is<std::string>())
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_run_mode"),
						TEXT("run_mode must be a string."));
				}
				const FString RunModeString =
					NeoLuaStr::ToFString(RunModeObject.as<std::string>());
				if (!ParseRunMode(RunModeString, RunMode))
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_run_mode"),
						FString::Printf(
							TEXT("Unsupported run_mode '%s'."),
							*RunModeString));
				}
			}

			int32 MaxItems = 256;
			const sol::object MaxItemsObject = Options["max_items"];
			if (MaxItemsObject.valid() && MaxItemsObject != sol::lua_nil)
			{
				double Value = 0.0;
				if (MaxItemsObject.is<int>())
				{
					Value = static_cast<double>(MaxItemsObject.as<int>());
				}
				else if (MaxItemsObject.is<double>())
				{
					Value = MaxItemsObject.as<double>();
				}
				else
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_max_items"),
						TEXT("max_items must be an integer from 1 through 2048."));
				}
				if (!FMath::IsFinite(Value)
					|| Value != FMath::TruncToDouble(Value)
					|| Value < 1.0
					|| Value > 2048.0)
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_max_items"),
						TEXT("max_items must be an integer from 1 through 2048."));
				}
				MaxItems = static_cast<int32>(Value);
			}

			FEnvQueryRequest Request(Query, Querier);
			Request.SetWorldOverride(World);

			const sol::object NamedParamsObject = Options["named_params"];
			if (NamedParamsObject.valid() && NamedParamsObject != sol::lua_nil)
			{
				if (!NamedParamsObject.is<sol::table>())
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_named_params"),
						TEXT("named_params must be a table."));
				}

				const sol::table NamedParams = NamedParamsObject.as<sol::table>();
				for (const auto& Pair : NamedParams)
				{
					if (!Pair.first.is<std::string>())
					{
						return MakeRunFailure(
							Lua,
							TEXT("invalid_named_param"),
							TEXT("named_params keys must be strings."));
					}

					const FString ParamName =
						NeoLuaStr::ToFString(Pair.first.as<std::string>());
					if (ParamName.IsEmpty())
					{
						return MakeRunFailure(
							Lua,
							TEXT("invalid_named_param"),
							TEXT("named_params keys must not be empty."));
					}

					const FName Name(*ParamName);
					if (Pair.second.is<bool>())
					{
						Request.SetBoolParam(Name, Pair.second.as<bool>());
					}
					else if (Pair.second.is<int>())
					{
						Request.SetIntParam(Name, Pair.second.as<int>());
					}
					else if (Pair.second.is<double>())
					{
						const double Value = Pair.second.as<double>();
						if (!FMath::IsFinite(Value)
							|| Value < -static_cast<double>(MAX_flt)
							|| Value > static_cast<double>(MAX_flt))
						{
							return MakeRunFailure(
								Lua,
								TEXT("invalid_named_param"),
								FString::Printf(
									TEXT("named parameter '%s' must be finite and fit in a float."),
									*ParamName));
						}
						Request.SetFloatParam(Name, static_cast<float>(Value));
					}
					else
					{
						return MakeRunFailure(
							Lua,
							TEXT("invalid_named_param"),
							FString::Printf(
								TEXT("named parameter '%s' must be a bool, integer, or number."),
								*ParamName));
					}
				}
			}

			TArray<FEQSContextOverride> ContextOverrides;
			TSet<UClass*> SeenContextClasses;
			const sol::object OverridesObject = Options["context_overrides"];
			if (OverridesObject.valid() && OverridesObject != sol::lua_nil)
			{
				if (!OverridesObject.is<sol::table>())
				{
					return MakeRunFailure(
						Lua,
						TEXT("invalid_context_overrides"),
						TEXT("context_overrides must be an array of {context, actor} tables."));
				}

				const sol::table Overrides = OverridesObject.as<sol::table>();
				for (size_t Index = 1; Index <= Overrides.size(); ++Index)
				{
					const sol::object OverrideObject = Overrides[Index];
					if (!OverrideObject.valid()
						|| OverrideObject == sol::lua_nil
						|| !OverrideObject.is<sol::table>())
					{
						return MakeRunFailure(
							Lua,
							TEXT("invalid_context_override"),
							FString::Printf(
								TEXT("context_overrides[%d] must be a table."),
								static_cast<int32>(Index)));
					}

					const sol::table OverrideTable = OverrideObject.as<sol::table>();
					const sol::object ContextObject = OverrideTable["context"];
					const sol::object ActorObject = OverrideTable["actor"];
					if (!ContextObject.valid()
						|| ContextObject == sol::lua_nil
						|| !ContextObject.is<std::string>()
						|| !ActorObject.valid()
						|| ActorObject == sol::lua_nil
						|| !ActorObject.is<std::string>())
					{
						return MakeRunFailure(
							Lua,
							TEXT("invalid_context_override"),
							FString::Printf(
								TEXT("context_overrides[%d] requires string context and actor fields."),
								static_cast<int32>(Index)));
					}

					const FString ContextSpec =
						NeoLuaStr::ToFString(ContextObject.as<std::string>());
					UClass* ContextClass = ResolveContextClass(ContextSpec);
					if (!ContextClass)
					{
						return MakeRunFailure(
							Lua,
							TEXT("context_not_found"),
							FString::Printf(
								TEXT("EQS context '%s' could not be resolved."),
								*ContextSpec));
					}
					if (SeenContextClasses.Contains(ContextClass))
					{
						return MakeRunFailure(
							Lua,
							TEXT("duplicate_context_override"),
							FString::Printf(
								TEXT("EQS context '%s' was overridden more than once."),
								*ContextClass->GetPathName()));
					}

					const FString ActorSelector =
						NeoLuaStr::ToFString(ActorObject.as<std::string>());
					FString OverrideActorError;
					AActor* ContextActor =
						ResolveUniqueActor(World, ActorSelector, OverrideActorError);
					if (!ContextActor)
					{
						return MakeRunFailure(
							Lua,
							TEXT("context_actor_not_found"),
							FString::Printf(
								TEXT("context_overrides[%d]: %s"),
								static_cast<int32>(Index),
								*OverrideActorError));
					}

					FEQSContextOverride& Override = ContextOverrides.AddDefaulted_GetRef();
					Override.ContextClass = ContextClass;
					Override.Actor = ContextActor;
					SeenContextClasses.Add(ContextClass);
				}
			}

			UEnvQueryManager* Manager = UEnvQueryManager::GetCurrent(World);
			if (!Manager)
			{
				return MakeRunFailure(
					Lua,
					TEXT("eqs_unavailable"),
					TEXT("The selected world has no active Environment Query manager."));
			}

			TSharedPtr<FEnvQueryInstance> Instance =
				Manager->PrepareQueryInstance(Request, RunMode);
			if (!Instance.IsValid())
			{
				return MakeRunFailure(
					Lua,
					TEXT("query_prepare_failed"),
					TEXT("The engine could not prepare the EQS query instance."));
			}

#if USE_EQS_DEBUGGER
			Instance->bStoreDebugInfo = true;
#endif

			for (const FEQSContextOverride& Override : ContextOverrides)
			{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
				FEnvQueryInstanceContextCacheItem CacheItem;
				CacheItem.Class = Override.ContextClass;
				UEnvQueryItemType_Actor::SetContextHelper(
					CacheItem.ContextData,
					Override.Actor);
				Instance->ContextCache.Add(MoveTemp(CacheItem));
#else
				FEnvQueryContextData ContextData;
				UEnvQueryItemType_Actor::SetContextHelper(
					ContextData,
					Override.Actor);
				Instance->ContextCache.Add(
					Override.ContextClass,
					MoveTemp(ContextData));
#endif
			}

			Manager->RunInstantQuery(Instance);

			int32 ResolvedPIEInstance = INDEX_NONE;
			if (World->WorldType == EWorldType::PIE && GEngine)
			{
				if (const FWorldContext* Context =
					GEngine->GetWorldContextFromWorld(World))
				{
					ResolvedPIEInstance = Context->PIEInstance;
				}
			}

			sol::table Result = BuildRunResult(
				Lua,
				Instance,
				World,
				Querier,
				ResolvedPIEInstance,
				MaxItems,
				ContextOverrides.Num());
			Session.Log(FString::Printf(
				TEXT("[%s] run() -> %s, %d generated, %d valid, %d rejected"),
				Instance->IsSuccessful() ? TEXT("OK") : TEXT("INFO"),
				*Instance->QueryName,
				Result.get_or("generated_count", 0),
				Result.get_or("valid_count", 0),
				Result.get_or("rejected_count", 0)));
			return Result;
		});

		// ================================================================
		// list(type, params?)
		// ================================================================
		AssetObj.set_function("list", [Query, &Session](sol::table Self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = Self["info"];
				if (InfoFn.valid()) return InfoFn(Self);
				return sol::lua_nil;
			}

			// ---- list("options") ----
			if (FType.Equals(TEXT("options"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				const TArray<UEnvQueryOption*>& Options = Query->GetOptions();
				sol::table Result = Lua.create_table();

				for (int32 i = 0; i < Options.Num(); i++)
				{
					const UEnvQueryOption* Option = Options[i];
					if (!Option) continue;

					sol::table OptEntry = Lua.create_table();
					OptEntry["index"] = i;

					if (Option->Generator)
					{
						OptEntry["generator_class"] = TCHAR_TO_UTF8(*Option->Generator->GetClass()->GetName());
						OptEntry["generator_title"] = TCHAR_TO_UTF8(*Option->Generator->GetDescriptionTitle().ToString());
						OptEntry["generator_details"] = TCHAR_TO_UTF8(*Option->Generator->GetDescriptionDetails().ToString());
						OptEntry["item_type"] = Option->Generator->ItemType
							? TCHAR_TO_UTF8(*Option->Generator->ItemType->GetName())
							: "None";
						OptEntry["auto_sort_tests"] = static_cast<bool>(Option->Generator->bAutoSortTests);
					}
					else
					{
						OptEntry["generator_class"] = "None";
						OptEntry["generator_title"] = "None";
						OptEntry["generator_details"] = "";
						OptEntry["item_type"] = "None";
						OptEntry["auto_sort_tests"] = false;
					}

					OptEntry["test_count"] = static_cast<int>(Option->Tests.Num());
					Result[i + 1] = OptEntry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"options\") -> %d"), Options.Num()));
				return Result;
			}

			// ---- list("tests", {option=N}) ----
			if (FType.Equals(TEXT("tests"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("test"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] list(\"tests\") -> {option=N} required (0-based)"));
					return sol::lua_nil;
				}

				sol::optional<int> OptIdx = Params.value().get<sol::optional<int>>("option");
				if (!OptIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] list(\"tests\") -> 'option' index required"));
					return sol::lua_nil;
				}

				const TArray<UEnvQueryOption*>& Options = Query->GetOptions();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					if (Options.Num() == 0)
						Session.Log(FString::Printf(TEXT("[FAIL] list(\"tests\") -> option %d out of range (no options exist)"), OptionIndex));
					else
						Session.Log(FString::Printf(TEXT("[FAIL] list(\"tests\") -> option %d out of range (0-%d)"), OptionIndex, Options.Num() - 1));
					return sol::lua_nil;
				}

				const UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"tests\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();
				for (int32 t = 0; t < Option->Tests.Num(); t++)
				{
					UEnvQueryTest* Test = Option->Tests[t];
					if (!Test) continue;

					sol::table TestEntry = Lua.create_table();
					TestEntry["index"] = t;
					TestEntry["class"] = TCHAR_TO_UTF8(*Test->GetClass()->GetName());
					TestEntry["title"] = TCHAR_TO_UTF8(*Test->GetDescriptionTitle().ToString());
					TestEntry["details"] = TCHAR_TO_UTF8(*Test->GetDescriptionDetails().ToString());
					TestEntry["purpose"] = TestPurposeToString(static_cast<EEnvTestPurpose::Type>(Test->TestPurpose.GetValue()));
					TestEntry["filter_type"] = FilterTypeToString(static_cast<EEnvTestFilterType::Type>(Test->FilterType.GetValue()));
					TestEntry["scoring_equation"] = ScoringEquationToString(static_cast<EEnvTestScoreEquation::Type>(Test->ScoringEquation.GetValue()));
					TestEntry["scoring_factor"] = Test->ScoringFactor.DefaultValue;
					TestEntry["comment"] = TCHAR_TO_UTF8(*Test->TestComment);
					TestEntry["normalization_type"] = (Test->NormalizationType == EEQSNormalizationType::Absolute) ? "Absolute" : "RelativeToScores";
					TestEntry["clamp_min_type"] = ClampTypeToString(static_cast<EEnvQueryTestClamping::Type>(Test->ClampMinType.GetValue()));
					TestEntry["clamp_max_type"] = ClampTypeToString(static_cast<EEnvQueryTestClamping::Type>(Test->ClampMaxType.GetValue()));
					TestEntry["score_clamp_min"] = Test->ScoreClampMin.DefaultValue;
					TestEntry["score_clamp_max"] = Test->ScoreClampMax.DefaultValue;
					TestEntry["float_value_min"] = Test->FloatValueMin.DefaultValue;
					TestEntry["float_value_max"] = Test->FloatValueMax.DefaultValue;
					TestEntry["bool_value"] = Test->BoolValue.DefaultValue;
					TestEntry["define_reference_value"] = Test->bDefineReferenceValue;
					if (Test->bDefineReferenceValue)
					{
						TestEntry["reference_value"] = Test->ReferenceValue.DefaultValue;
					}

					// Editable subclass properties
					TestEntry["properties"] = GetEditableProperties(Test, UEnvQueryTest::StaticClass(), Lua);

					Result[t + 1] = TestEntry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"tests\", option=%d) -> %d"), OptionIndex, Option->Tests.Num()));
				return Result;
			}

			// ---- list("generators") ----
			if (FType.Equals(TEXT("generators"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("generator"), ESearchCase::IgnoreCase))
			{
				TArray<UClass*> DerivedClasses;
				GetDerivedClasses(UEnvQueryGenerator::StaticClass(), DerivedClasses);

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (UClass* Cls : DerivedClasses)
				{
					if (Cls->HasAnyClassFlags(CLASS_Abstract)) continue;

					sol::table Entry = Lua.create_table();
					Entry["class_name"] = TCHAR_TO_UTF8(*Cls->GetName());
					FString DisplayName = Cls->GetName();
					DisplayName.RemoveFromStart(TEXT("EnvQueryGenerator_"));
					Entry["display_name"] = TCHAR_TO_UTF8(*DisplayName);
					Result[Idx++] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"generators\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("test_types") ----
			if (FType.Equals(TEXT("test_types"), ESearchCase::IgnoreCase))
			{
				TArray<UClass*> DerivedClasses;
				GetDerivedClasses(UEnvQueryTest::StaticClass(), DerivedClasses);

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (UClass* Cls : DerivedClasses)
				{
					if (Cls->HasAnyClassFlags(CLASS_Abstract)) continue;

					sol::table Entry = Lua.create_table();
					Entry["class_name"] = TCHAR_TO_UTF8(*Cls->GetName());
					FString DisplayName = Cls->GetName();
					DisplayName.RemoveFromStart(TEXT("EnvQueryTest_"));
					Entry["display_name"] = TCHAR_TO_UTF8(*DisplayName);
					Result[Idx++] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"test_types\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("contexts") ----
			if (FType.Equals(TEXT("contexts"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("context"), ESearchCase::IgnoreCase))
			{
				TArray<UClass*> DerivedClasses;
				GetDerivedClasses(UEnvQueryContext::StaticClass(), DerivedClasses);

				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (UClass* Cls : DerivedClasses)
				{
					if (Cls->HasAnyClassFlags(CLASS_Abstract)) continue;

					sol::table Entry = Lua.create_table();
					Entry["class_name"] = TCHAR_TO_UTF8(*Cls->GetName());
					FString DisplayName = Cls->GetName();
					DisplayName.RemoveFromStart(TEXT("EnvQueryContext_"));
					Entry["display_name"] = TCHAR_TO_UTF8(*DisplayName);

					// Include tooltip/description from class metadata if available
					FString Tooltip = GetClassTooltipDescription(Cls);
					if (!Tooltip.IsEmpty())
					{
						Entry["description"] = TCHAR_TO_UTF8(*Tooltip);
					}
					Result[Idx++] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"contexts\") -> %d"), Idx - 1));
				return Result;
			}

			// ---- list("params") ----
			if (FType.Equals(TEXT("params"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("parameters"), ESearchCase::IgnoreCase))
			{
				TArray<FAIDynamicParam> NamedValues;
				// CollectQueryParams requires a UObject owner — use the query itself as a dummy owner
				Query->CollectQueryParams(*Query, NamedValues);

				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < NamedValues.Num(); i++)
				{
					const FAIDynamicParam& Param = NamedValues[i];
					sol::table Entry = Lua.create_table();
					Entry["name"] = TCHAR_TO_UTF8(*Param.ParamName.ToString());

					switch (Param.ParamType)
					{
					case EAIParamType::Float: Entry["type"] = "Float"; break;
					case EAIParamType::Int:   Entry["type"] = "Int"; break;
					case EAIParamType::Bool:  Entry["type"] = "Bool"; break;
					default:                  Entry["type"] = "Unknown"; break;
					}

					Entry["default_value"] = Param.Value;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
					Entry["allow_bb_key"] = static_cast<bool>(Param.bAllowBBKey);
#endif
					Result[i + 1] = Entry;
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"params\") -> %d"), NamedValues.Num()));
				return Result;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: options, tests, generators, test_types, contexts, params"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// add(type, params)
		// ================================================================
		AssetObj.set_function("add", [Query, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);

			// ---- add("option", {generator="SimpleGrid"}) ----
			if (FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"option\") -> {generator=..} required"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				std::string GenName = P.get_or<std::string>("generator", "");
				if (GenName.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"option\") -> 'generator' class name required"));
					return sol::lua_nil;
				}

				FString FGenName = NeoLuaStr::ToFString(GenName);
				UClass* GenClass = ResolveClassByName(UEnvQueryGenerator::StaticClass(), FGenName);
				if (!GenClass)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"option\") -> generator class '%s' not found. Use list(\"generators\") to see available."), *FGenName));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Add Option")));
				Query->Modify();

				UEnvQueryOption* NewOption = NewObject<UEnvQueryOption>(Query);
				UEnvQueryGenerator* NewGen = NewObject<UEnvQueryGenerator>(NewOption, GenClass);
				NewOption->SetFlags(RF_Transactional);
				InitializeEQSNode(NewGen);
				NewOption->Generator = NewGen;

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				Options.Add(NewOption);

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				int32 NewIndex = Options.Num() - 1;
				Session.Log(FString::Printf(TEXT("[OK] add(\"option\", generator=\"%s\") -> index %d"), *GenClass->GetName(), NewIndex));
				return sol::make_object(Lua, NewIndex);
			}

			// ---- add("test", {option=N, type="Distance"}) ----
			if (FType.Equals(TEXT("test"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"test\") -> {option=N, type=..} required"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				sol::optional<int> OptIdx = P.get<sol::optional<int>>("option");
				if (!OptIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"test\") -> 'option' index required (0-based)"));
					return sol::lua_nil;
				}

				std::string TestTypeName = P.get_or<std::string>("type", "");
				if (TestTypeName.empty())
				{
					Session.Log(TEXT("[FAIL] add(\"test\") -> 'type' class name required"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					if (Options.Num() == 0)
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> option %d out of range (no options exist)"), OptionIndex));
					else
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> option %d out of range (0-%d)"), OptionIndex, Options.Num() - 1));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				FString FTestName = NeoLuaStr::ToFString(TestTypeName);
				UClass* TestClass = ResolveClassByName(UEnvQueryTest::StaticClass(), FTestName);
				if (!TestClass)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> test class '%s' not found. Use list(\"test_types\") to see available."), *FTestName));
					return sol::lua_nil;
				}

				UEnvQueryGenerator* Generator = Option->Generator;
				if (!Generator || !Generator->IsValidGenerator())
				{
					const FString GeneratorClassName = Generator ? Generator->GetClass()->GetName() : TEXT("<none>");
					UClass* GeneratorItemClass = Generator ? Generator->ItemType.Get() : nullptr;
					const FString GeneratorItemTypeName = GeneratorItemClass ? GeneratorItemClass->GetName() : TEXT("<none>");
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> option %d generator '%s' has invalid item type '%s'; cannot add test '%s'"),
						OptionIndex, *GeneratorClassName, *GeneratorItemTypeName, *TestClass->GetName()));
					return sol::lua_nil;
				}

				UEnvQueryTest* TestCDO = TestClass->GetDefaultObject<UEnvQueryTest>();
				if (!TestCDO)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> test class '%s' has no default object"), *TestClass->GetName()));
					return sol::lua_nil;
				}

				const TSubclassOf<UEnvQueryItemType> GeneratedItemType = Generator->ItemType;
				if (!TestCDO->IsSupportedItem(GeneratedItemType))
				{
					UClass* GeneratedItemClass = GeneratedItemType.Get();
					UClass* TestValidItemClass = TestCDO->ValidItemType.Get();
					const FString GeneratorItemTypeName = GeneratedItemClass ? GeneratedItemClass->GetName() : TEXT("<none>");
					const FString TestValidItemTypeName = TestValidItemClass ? TestValidItemClass->GetName() : TEXT("<none>");
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"test\") -> test '%s' supports item type '%s' but option %d generator '%s' produces '%s'"),
						*TestClass->GetName(), *TestValidItemTypeName, OptionIndex, *Generator->GetClass()->GetName(), *GeneratorItemTypeName));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Add Test")));
				Query->Modify();

				UEnvQueryTest* NewTest = NewObject<UEnvQueryTest>(Option, TestClass);
				InitializeEQSNode(NewTest);
				Option->Tests.Add(NewTest);

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				int32 NewTestIndex = Option->Tests.Num() - 1;
				Session.Log(FString::Printf(TEXT("[OK] add(\"test\", option=%d, type=\"%s\") -> test index %d"), OptionIndex, *TestClass->GetName(), NewTestIndex));
				return sol::make_object(Lua, NewTestIndex);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: option, test"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// remove(type, id)
		// ================================================================
		AssetObj.set_function("remove", [Query, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);

			// ---- remove("option", N) ----
			if (FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				int32 OptionIndex = -1;
				if (Id.is<int>()) OptionIndex = Id.as<int>();
				else if (Id.is<double>()) OptionIndex = static_cast<int32>(Id.as<double>());
				else
				{
					Session.Log(TEXT("[FAIL] remove(\"option\") -> 0-based index required"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					if (Options.Num() == 0)
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"option\") -> index %d out of range (no options exist)"), OptionIndex));
					else
						Session.Log(FString::Printf(TEXT("[FAIL] remove(\"option\") -> index %d out of range (0-%d)"), OptionIndex, Options.Num() - 1));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Remove Option")));
				Query->Modify();

				if (GetEQSGraph(Query))
				{
					if (!RemoveGraphOption(Query, OptionIndex, Session))
					{
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] remove(\"option\", %d)"), OptionIndex));
					return sol::make_object(Lua, true);
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				Options.RemoveAt(OptionIndex);

				// Clean up orphaned UObjects by renaming to transient package
				if (Option)
				{
					// Clean up tests first
					for (UEnvQueryTest* Test : Option->Tests)
					{
						if (Test)
						{
							Test->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
						}
					}
					// Clean up generator
					if (Option->Generator)
					{
						Option->Generator->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
					}
					Option->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
				}

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] remove(\"option\", %d)"), OptionIndex));
				return sol::make_object(Lua, true);
			}

			// ---- remove("test", {option=N, index=M}) ----
			if (FType.Equals(TEXT("test"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] remove(\"test\") -> {option=N, index=M} required (0-based)"));
					return sol::lua_nil;
				}
				sol::table P = Id.as<sol::table>();

				sol::optional<int> OptIdx = P.get<sol::optional<int>>("option");
				sol::optional<int> TestIdx = P.get<sol::optional<int>>("index");
				if (!OptIdx.has_value() || !TestIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] remove(\"test\") -> both 'option' and 'index' required"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> option %d out of range"), OptionIndex));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				int32 TestIndex = TestIdx.value();
				if (TestIndex < 0 || TestIndex >= Option->Tests.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"test\") -> test index %d out of range (0-%d)"), TestIndex, Option->Tests.Num() - 1));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Remove Test")));
				Query->Modify();

				if (GetEQSGraph(Query))
				{
					if (!RemoveGraphTest(Query, OptionIndex, TestIndex, Session))
					{
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] remove(\"test\", option=%d, index=%d)"), OptionIndex, TestIndex));
					return sol::make_object(Lua, true);
				}

				UEnvQueryTest* RemovedTest = Option->Tests[TestIndex];
				Option->Tests.RemoveAt(TestIndex);

				// Clean up orphaned test UObject
				if (RemovedTest)
				{
					RemovedTest->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
				}

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] remove(\"test\", option=%d, index=%d)"), OptionIndex, TestIndex));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type. Valid: option, test"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// configure(type, params)
		// ================================================================
		AssetObj.set_function("configure", [Query, &Session](sol::table /*self*/,
			const std::string& Type, sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);

			// ---- configure("test", {option=N, index=M, purpose=.., ...}) ----
			if (FType.Equals(TEXT("test"), ESearchCase::IgnoreCase))
			{
				sol::optional<int> OptIdx = Params.get<sol::optional<int>>("option");
				sol::optional<int> TestIdx = Params.get<sol::optional<int>>("index");
				if (!OptIdx.has_value() || !TestIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"test\") -> 'option' and 'index' required (0-based)"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"test\") -> option %d out of range"), OptionIndex));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"test\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				int32 TestIndex = TestIdx.value();
				if (TestIndex < 0 || TestIndex >= Option->Tests.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"test\") -> test %d out of range (0-%d)"), TestIndex, Option->Tests.Num() - 1));
					return sol::lua_nil;
				}

				UEnvQueryTest* Test = Option->Tests[TestIndex];
				if (!Test)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"test\") -> test %d is null"), TestIndex));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Configure Test")));
				Query->Modify();
				Test->Modify();

				// Base test properties
				std::string PurposeStr = Params.get_or<std::string>("purpose", "");
				if (!PurposeStr.empty())
				{
					Test->TestPurpose = StringToTestPurpose(NeoLuaStr::ToFString(PurposeStr));
				}

				std::string FilterTypeStr = Params.get_or<std::string>("filter_type", "");
				if (!FilterTypeStr.empty())
				{
					Test->FilterType = StringToFilterType(NeoLuaStr::ToFString(FilterTypeStr));
				}

				std::string ScoringEqStr = Params.get_or<std::string>("scoring_equation", "");
				if (!ScoringEqStr.empty())
				{
					Test->ScoringEquation = StringToScoringEquation(NeoLuaStr::ToFString(ScoringEqStr));
				}

				sol::optional<double> ScoringFactorVal = Params.get<sol::optional<double>>("scoring_factor");
				if (ScoringFactorVal.has_value())
				{
					Test->ScoringFactor.DefaultValue = static_cast<float>(ScoringFactorVal.value());
				}

				std::string CommentStr = Params.get_or<std::string>("comment", "");
				if (!CommentStr.empty())
				{
					Test->TestComment = NeoLuaStr::ToFString(CommentStr);
				}

				sol::optional<double> FloatMinVal = Params.get<sol::optional<double>>("float_value_min");
				if (FloatMinVal.has_value())
				{
					Test->FloatValueMin.DefaultValue = static_cast<float>(FloatMinVal.value());
				}

				sol::optional<double> FloatMaxVal = Params.get<sol::optional<double>>("float_value_max");
				if (FloatMaxVal.has_value())
				{
					Test->FloatValueMax.DefaultValue = static_cast<float>(FloatMaxVal.value());
				}

				sol::optional<bool> BoolVal = Params.get<sol::optional<bool>>("bool_value");
				if (BoolVal.has_value())
				{
					Test->BoolValue.DefaultValue = BoolVal.value();
				}

				std::string ClampMinStr = Params.get_or<std::string>("clamp_min_type", "");
				if (!ClampMinStr.empty())
				{
					if (ClampMinStr == "None" || ClampMinStr == "none") Test->ClampMinType = EEnvQueryTestClamping::None;
					else if (ClampMinStr == "SpecifiedValue") Test->ClampMinType = EEnvQueryTestClamping::SpecifiedValue;
					else if (ClampMinStr == "FilterThreshold") Test->ClampMinType = EEnvQueryTestClamping::FilterThreshold;
				}

				std::string ClampMaxStr = Params.get_or<std::string>("clamp_max_type", "");
				if (!ClampMaxStr.empty())
				{
					if (ClampMaxStr == "None" || ClampMaxStr == "none") Test->ClampMaxType = EEnvQueryTestClamping::None;
					else if (ClampMaxStr == "SpecifiedValue") Test->ClampMaxType = EEnvQueryTestClamping::SpecifiedValue;
					else if (ClampMaxStr == "FilterThreshold") Test->ClampMaxType = EEnvQueryTestClamping::FilterThreshold;
				}

				sol::optional<double> ScoreClampMinVal = Params.get<sol::optional<double>>("score_clamp_min");
				if (ScoreClampMinVal.has_value())
				{
					Test->ScoreClampMin.DefaultValue = static_cast<float>(ScoreClampMinVal.value());
				}

				sol::optional<double> ScoreClampMaxVal = Params.get<sol::optional<double>>("score_clamp_max");
				if (ScoreClampMaxVal.has_value())
				{
					Test->ScoreClampMax.DefaultValue = static_cast<float>(ScoreClampMaxVal.value());
				}

				// Normalization type
				std::string NormTypeStr = Params.get_or<std::string>("normalization_type", "");
				if (!NormTypeStr.empty())
				{
					if (NormTypeStr == "Absolute" || NormTypeStr == "absolute")
						Test->NormalizationType = EEQSNormalizationType::Absolute;
					else if (NormTypeStr == "RelativeToScores" || NormTypeStr == "relative")
						Test->NormalizationType = EEQSNormalizationType::RelativeToScores;
				}

				// Reference value
				sol::optional<bool> DefRefVal = Params.get<sol::optional<bool>>("define_reference_value");
				if (DefRefVal.has_value())
				{
					Test->bDefineReferenceValue = DefRefVal.value();
				}

				sol::optional<double> RefVal = Params.get<sol::optional<double>>("reference_value");
				if (RefVal.has_value())
				{
					Test->ReferenceValue.DefaultValue = static_cast<float>(RefVal.value());
					Test->bDefineReferenceValue = true;
				}

				// Multi-context operators
				std::string MultiFilterOpStr = Params.get_or<std::string>("multi_context_filter_op", "");
				if (!MultiFilterOpStr.empty())
				{
					if (MultiFilterOpStr == "AllPass" || MultiFilterOpStr == "allpass")
						Test->MultipleContextFilterOp = EEnvTestFilterOperator::AllPass;
					else if (MultiFilterOpStr == "AnyPass" || MultiFilterOpStr == "anypass")
						Test->MultipleContextFilterOp = EEnvTestFilterOperator::AnyPass;
				}

				std::string MultiScoreOpStr = Params.get_or<std::string>("multi_context_score_op", "");
				if (!MultiScoreOpStr.empty())
				{
					if (MultiScoreOpStr == "AverageScore" || MultiScoreOpStr == "average")
						Test->MultipleContextScoreOp = EEnvTestScoreOperator::AverageScore;
					else if (MultiScoreOpStr == "MinScore" || MultiScoreOpStr == "min")
						Test->MultipleContextScoreOp = EEnvTestScoreOperator::MinScore;
					else if (MultiScoreOpStr == "MaxScore" || MultiScoreOpStr == "max")
						Test->MultipleContextScoreOp = EEnvTestScoreOperator::MaxScore;
					else if (MultiScoreOpStr == "Multiply" || MultiScoreOpStr == "multiply")
						Test->MultipleContextScoreOp = EEnvTestScoreOperator::Multiply;
				}

				// Subclass-specific properties via reflection
				// Iterate Params table for any keys not in the known set
				static const TSet<FString> KnownKeys = {
					TEXT("option"), TEXT("index"), TEXT("purpose"), TEXT("filter_type"),
					TEXT("scoring_equation"), TEXT("scoring_factor"), TEXT("comment"),
					TEXT("float_value_min"), TEXT("float_value_max"), TEXT("bool_value"),
					TEXT("clamp_min_type"), TEXT("clamp_max_type"),
					TEXT("score_clamp_min"), TEXT("score_clamp_max"),
					TEXT("normalization_type"), TEXT("define_reference_value"), TEXT("reference_value"),
					TEXT("multi_context_filter_op"), TEXT("multi_context_score_op")
				};

				for (auto& kv : Params)
				{
					if (!kv.first.is<std::string>()) continue;
					FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());
					if (KnownKeys.Contains(Key)) continue;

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

					FString PropertyError;
					if (!SetPropertyByReflection(Test, Key, ValueStr, PropertyError))
					{
						Session.Log(FString::Printf(
							TEXT("[WARN] configure(\"test\") -> property '%s' could not be set: %s"),
							*Key,
							*PropertyError));
					}
					else
					{
						// Several native EQS nodes update dependent runtime state
						// from the precise changed-property event. Pathfinding, for
						// example, switches between bool and float work when
						// TestMode changes. A null catch-all event leaves the
						// serialized value and executable behavior inconsistent.
						NotifyPostEditChange(
							Test,
							NeoLuaProperty::FindPropertyByName(Test->GetClass(), Key));
					}
				}

				// Call UpdatePreviewData to refresh scoring preview (PostEditChangeProperty triggers this for specific properties)
				Test->UpdatePreviewData();
				NotifyPostEditChange(Test);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] configure(\"test\", option=%d, index=%d)"), OptionIndex, TestIndex));
				return sol::make_object(Lua, true);
			}

			// ---- configure("generator", {option=N, ...}) ----
			if (FType.Equals(TEXT("generator"), ESearchCase::IgnoreCase))
			{
				sol::optional<int> OptIdx = Params.get<sol::optional<int>>("option");
				if (!OptIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"generator\") -> 'option' index required (0-based)"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"generator\") -> option %d out of range"), OptionIndex));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option || !Option->Generator)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"generator\") -> option %d has no generator"), OptionIndex));
					return sol::lua_nil;
				}

				UEnvQueryGenerator* Gen = Option->Generator;

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Configure Generator")));
				Query->Modify();
				Gen->Modify();

				// Set properties via reflection
				static const TSet<FString> GenKnownKeys = { TEXT("option") };

				for (auto& kv : Params)
				{
					if (!kv.first.is<std::string>()) continue;
					FString Key = NeoLuaStr::ToFString(kv.first.as<std::string>());
					if (GenKnownKeys.Contains(Key)) continue;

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

					FString PropertyError;
					if (!SetPropertyByReflection(Gen, Key, ValueStr, PropertyError))
					{
						Session.Log(FString::Printf(
							TEXT("[WARN] configure(\"generator\") -> property '%s' could not be set: %s"),
							*Key,
							*PropertyError));
					}
					else
					{
						NotifyPostEditChange(
							Gen,
							NeoLuaProperty::FindPropertyByName(Gen->GetClass(), Key));
					}
				}

				NotifyPostEditChange(Gen);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] configure(\"generator\", option=%d)"), OptionIndex));
				return sol::make_object(Lua, true);
			}

			// ---- configure("option", {index=N, generator="ActorsOfClass"}) ----
			if (FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				sol::optional<int> OptIdx = Params.get<sol::optional<int>>("index");
				if (!OptIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] configure(\"option\") -> 'index' required (0-based)"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					if (Options.Num() == 0)
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"option\") -> index %d out of range (no options exist)"), OptionIndex));
					else
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"option\") -> index %d out of range (0-%d)"), OptionIndex, Options.Num() - 1));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"option\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				// Replace generator if specified
				std::string NewGenName = Params.get_or<std::string>("generator", "");
				if (!NewGenName.empty())
				{
					FString FGenName = NeoLuaStr::ToFString(NewGenName);
					UClass* GenClass = ResolveClassByName(UEnvQueryGenerator::StaticClass(), FGenName);
					if (!GenClass)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"option\") -> generator class '%s' not found"), *FGenName));
						return sol::lua_nil;
					}

					const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Replace Generator")));
					Query->Modify();

					// Clean up old generator
					if (Option->Generator)
					{
						Option->Generator->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
					}

					UEnvQueryGenerator* NewGen = NewObject<UEnvQueryGenerator>(Option, GenClass);
					InitializeEQSNode(NewGen);
					Option->Generator = NewGen;

					NotifyPostEditChange(Query);
					SyncEditorGraph(Query);
					Query->MarkPackageDirty();

					Session.Log(FString::Printf(TEXT("[OK] configure(\"option\", index=%d, generator=\"%s\")"), OptionIndex, *GenClass->GetName()));
					return sol::make_object(Lua, true);
				}

				Session.Log(TEXT("[FAIL] configure(\"option\") -> 'generator' required"));
				return sol::lua_nil;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> unknown type. Valid: test, generator, option"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// reorder(type, params)
		// ================================================================
		AssetObj.set_function("reorder", [Query, &Session](sol::table /*self*/,
			const std::string& Type, sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);

			// ---- reorder("option", {from=N, to=M}) ----
			if (FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				sol::optional<int> FromIdx = Params.get<sol::optional<int>>("from");
				sol::optional<int> ToIdx = Params.get<sol::optional<int>>("to");
				if (!FromIdx.has_value() || !ToIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] reorder(\"option\") -> 'from' and 'to' required (0-based)"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 From = FromIdx.value();
				int32 To = ToIdx.value();

				if (From < 0 || From >= Options.Num() || To < 0 || To >= Options.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"option\") -> indices out of range (0-%d)"), Options.Num() - 1));
					return sol::lua_nil;
				}

				if (From == To)
				{
					Session.Log(FString::Printf(TEXT("[OK] reorder(\"option\", from=%d, to=%d) -> no change"), From, To));
					return sol::make_object(Lua, true);
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Reorder Option")));
				Query->Modify();

				if (GetEQSGraph(Query))
				{
					if (!ReorderGraphOption(Query, From, To, Session))
					{
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] reorder(\"option\", from=%d, to=%d)"), From, To));
					return sol::make_object(Lua, true);
				}

				TObjectPtr<UEnvQueryOption> MovedOption = Options[From];
				Options.RemoveAt(From);
				Options.Insert(MovedOption, To);

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] reorder(\"option\", from=%d, to=%d)"), From, To));
				return sol::make_object(Lua, true);
			}

			// ---- reorder("test", {option=N, from=A, to=B}) ----
			if (FType.Equals(TEXT("test"), ESearchCase::IgnoreCase))
			{
				sol::optional<int> OptIdx = Params.get<sol::optional<int>>("option");
				sol::optional<int> FromIdx = Params.get<sol::optional<int>>("from");
				sol::optional<int> ToIdx = Params.get<sol::optional<int>>("to");
				if (!OptIdx.has_value() || !FromIdx.has_value() || !ToIdx.has_value())
				{
					Session.Log(TEXT("[FAIL] reorder(\"test\") -> 'option', 'from', and 'to' required (0-based)"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				int32 OptionIndex = OptIdx.value();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"test\") -> option %d out of range"), OptionIndex));
					return sol::lua_nil;
				}

				UEnvQueryOption* Option = Options[OptionIndex];
				if (!Option)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"test\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				int32 From = FromIdx.value();
				int32 To = ToIdx.value();

				if (From < 0 || From >= Option->Tests.Num() || To < 0 || To >= Option->Tests.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"test\") -> indices out of range (0-%d)"), Option->Tests.Num() - 1));
					return sol::lua_nil;
				}

				if (From == To)
				{
					Session.Log(FString::Printf(TEXT("[OK] reorder(\"test\", option=%d, from=%d, to=%d) -> no change"), OptionIndex, From, To));
					return sol::make_object(Lua, true);
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Reorder Test")));
				Query->Modify();

				if (GetEQSGraph(Query))
				{
					if (!ReorderGraphTest(Query, OptionIndex, From, To, Session))
					{
						return sol::lua_nil;
					}

					Session.Log(FString::Printf(TEXT("[OK] reorder(\"test\", option=%d, from=%d, to=%d)"), OptionIndex, From, To));
					return sol::make_object(Lua, true);
				}

				TObjectPtr<UEnvQueryTest> MovedTest = Option->Tests[From];
				Option->Tests.RemoveAt(From);
				Option->Tests.Insert(MovedTest, To);

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				Session.Log(FString::Printf(TEXT("[OK] reorder(\"test\", option=%d, from=%d, to=%d)"), OptionIndex, From, To));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] reorder(\"%s\") -> unknown type. Valid: option, test"), *FType));
			return sol::lua_nil;
		});

		// ================================================================
		// duplicate(type, index)
		// ================================================================
		AssetObj.set_function("duplicate", [Query, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			FString FType = NeoLuaStr::ToFString(Type);

			// ---- duplicate("option", N) ----
			if (FType.Equals(TEXT("option"), ESearchCase::IgnoreCase))
			{
				int32 OptionIndex = -1;
				if (Id.is<int>()) OptionIndex = Id.as<int>();
				else if (Id.is<double>()) OptionIndex = static_cast<int32>(Id.as<double>());
				else
				{
					Session.Log(TEXT("[FAIL] duplicate(\"option\") -> 0-based index required"));
					return sol::lua_nil;
				}

				TArray<TObjectPtr<UEnvQueryOption>>& Options = Query->GetOptionsMutable();
				if (OptionIndex < 0 || OptionIndex >= Options.Num())
				{
					if (Options.Num() == 0)
						Session.Log(FString::Printf(TEXT("[FAIL] duplicate(\"option\") -> index %d out of range (no options exist)"), OptionIndex));
					else
						Session.Log(FString::Printf(TEXT("[FAIL] duplicate(\"option\") -> index %d out of range (0-%d)"), OptionIndex, Options.Num() - 1));
					return sol::lua_nil;
				}

				UEnvQueryOption* SourceOption = Options[OptionIndex];
				if (!SourceOption)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] duplicate(\"option\") -> option %d is null"), OptionIndex));
					return sol::lua_nil;
				}

				const FScopedTransaction Transaction(FText::FromString(TEXT("EQS: Duplicate Option")));
				Query->Modify();

				UEnvQueryOption* NewOption = NewObject<UEnvQueryOption>(Query);
				NewOption->SetFlags(RF_Transactional);

				// Duplicate generator
				if (SourceOption->Generator)
				{
					UEnvQueryGenerator* NewGen = DuplicateObject<UEnvQueryGenerator>(SourceOption->Generator, NewOption);
					InitializeEQSNode(NewGen);
					NewOption->Generator = NewGen;
				}

				// Duplicate tests
				for (UEnvQueryTest* SourceTest : SourceOption->Tests)
				{
					if (!SourceTest) continue;
					UEnvQueryTest* NewTest = DuplicateObject<UEnvQueryTest>(SourceTest, NewOption);
					InitializeEQSNode(NewTest);
					NewOption->Tests.Add(NewTest);
				}

				Options.Insert(NewOption, OptionIndex + 1);

				NotifyPostEditChange(Query);
				SyncEditorGraph(Query);
				Query->MarkPackageDirty();

				int32 NewIndex = OptionIndex + 1;
				Session.Log(FString::Printf(TEXT("[OK] duplicate(\"option\", %d) -> new index %d"), OptionIndex, NewIndex));
				return sol::make_object(Lua, NewIndex);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] duplicate(\"%s\") -> unknown type. Valid: option"), *FType));
			return sol::lua_nil;
		});
	});
}

namespace NSAIEQSExtension
{
	const TArray<FLuaFunctionDoc>& GetEQSLuaDocs()
	{
		return EQSDocs;
	}

	void BindEQSLua(sol::state& Lua, FLuaSessionData& Session)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("EnvironmentQueryEditor")))
		{
			Session.Log(TEXT("[WARN] EnvironmentQueryEditor plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
			return;
		}
		BindEQS(Lua, Session);
	}
}


#endif
