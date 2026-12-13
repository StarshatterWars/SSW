#ifndef WITH_NSAI_STATETREE_INTEGRATION
#define WITH_NSAI_STATETREE_INTEGRATION 0
#endif
#if WITH_NSAI_STATETREE_INTEGRATION
#include "Misc/EngineVersionComparison.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeTypes.h"
#include "StateTreeSchema.h"
#include "StateTreeEditorNode.h"
#include "StateTreeTaskBase.h"
#include "StateTreeEvaluatorBase.h"
#include "StateTreeConditionBase.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
#include "StateTreePropertyFunctionBase.h"
#endif
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
#include "StateTreeConsiderationBase.h"
#include "StateTreeEditingSubsystem.h"
#endif
#include "StateTreeCompiler.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditorPropertyBindings.h"
#include "StateTreeEditorModule.h"
#include "StateTreeNodeClassCache.h"
#include "PropertyBindingPath.h"
#include "ScopedTransaction.h"
#include "Lua/LuaOwnedTransaction.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Logging/TokenizedMessage.h"
#include "GameplayTagsManager.h"
#include "GameplayTagsEditorModule.h"

#include "StructUtils/PropertyBag.h"
#include "Modules/ModuleManager.h"
#include "StateTreeDelegates.h"
#include "StateTreeExtensionBinding.h"
#include "Blueprint/StateTreeConditionBlueprintBase.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
#include "Blueprint/StateTreeConsiderationBlueprintBase.h"
#endif
#include "Blueprint/StateTreeEvaluatorBlueprintBase.h"
#include "Blueprint/StateTreeTaskBlueprintBase.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StateTreeComponentSchema.h"
#include "Editor.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#endif

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#if WITH_DEV_AUTOMATION_TESTS
// Failure injection for configure("schema") (dev/test builds only). Stage 1
// forces the post-write "did not preserve the requested value" refusal after
// the first property has been written, so the explicit compensation and the
// own-transaction rule are exercised without a real reflection mismatch.
static int32 GStateTreeSchemaApplyFailureStage = 0;
#endif

// StateTree editor bindings require UE 5.5+ (many types/members added in 5.5)
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5

// ============================================================================
// Helpers
// ============================================================================

namespace
{

struct FResolvedSTNodeType
{
	const UScriptStruct* ScriptStruct = nullptr;
	UClass* BlueprintClass = nullptr;

	bool IsValid() const
	{
		return ScriptStruct != nullptr || BlueprintClass != nullptr;
	}

	FString GetLogName() const
	{
		if (BlueprintClass)
		{
			return BlueprintClass->GetName();
		}
		return ScriptStruct ? ScriptStruct->GetName() : FString();
	}
};

UStateTreeState* FindStateRecursive(UStateTreeState* State, const FString& Name)
{
	if (!State) return nullptr;
	if (State->Name.ToString().Equals(Name, ESearchCase::IgnoreCase)) return State;
	for (UStateTreeState* Child : State->Children)
	{
		UStateTreeState* Found = FindStateRecursive(Child, Name);
		if (Found) return Found;
	}
	return nullptr;
}

UStateTreeState* FindStateInEditor(UStateTreeEditorData* ED, const FString& Name)
{
	if (!ED || Name.IsEmpty()) return nullptr;
	for (UStateTreeState* Sub : ED->SubTrees)
	{
		UStateTreeState* Found = FindStateRecursive(Sub, Name);
		if (Found) return Found;
	}
	return nullptr;
}

void LoadCommonStateTreeSchemaModules()
{
	static bool bAttempted = false;
	if (bAttempted)
	{
		return;
	}
	bAttempted = true;

	const TCHAR* ModuleNames[] =
	{
		TEXT("StateTreeModule"),
		TEXT("GameplayStateTreeModule"),
		TEXT("GameplayInteractionsModule"),
		TEXT("MassAIBehavior"),
		TEXT("GameplayCameras"),
		TEXT("UAFStateTree"),
	};

	for (const TCHAR* ModuleName : ModuleNames)
	{
		FModuleManager::Get().LoadModulePtr<IModuleInterface>(ModuleName);
	}
}

void LoadKnownStateTreeSchemaClasses()
{
	LoadCommonStateTreeSchemaModules();

	const TCHAR* SchemaPaths[] =
	{
		TEXT("/Script/GameplayStateTreeModule.StateTreeComponentSchema"),
		TEXT("/Script/GameplayStateTreeModule.StateTreeAIComponentSchema"),
		TEXT("/Script/GameplayInteractionsModule.GameplayInteractionStateTreeSchema"),
		TEXT("/Script/MassAIBehavior.MassStateTreeSchema"),
		TEXT("/Script/GameplayCameras.CameraDirectorStateTreeSchema"),
		TEXT("/Script/UAFStateTree.StateTreeAnimNextSchema"),
	};

	for (const TCHAR* SchemaPath : SchemaPaths)
	{
		StaticLoadClass(UStateTreeSchema::StaticClass(), nullptr, SchemaPath);
	}
}

UClass* FindStateTreeSchemaClass(const FString& ClassName)
{
	if (ClassName.IsEmpty())
	{
		return nullptr;
	}

	LoadKnownStateTreeSchemaClasses();

	if (ClassName.StartsWith(TEXT("/Script/")))
	{
		return StaticLoadClass(UStateTreeSchema::StaticClass(), nullptr, *ClassName);
	}

	TArray<FString> SearchNames;
	SearchNames.Add(ClassName);
	if (!ClassName.StartsWith(TEXT("U")))
	{
		SearchNames.Add(TEXT("U") + ClassName);
	}
	if (ClassName.Equals(TEXT("AnimNextStateTreeSchema"), ESearchCase::IgnoreCase))
	{
		SearchNames.Add(TEXT("UStateTreeAnimNextSchema"));
		SearchNames.Add(TEXT("StateTreeAnimNextSchema"));
	}

	const TCHAR* SchemaPaths[] =
	{
		TEXT("/Script/GameplayStateTreeModule.StateTreeComponentSchema"),
		TEXT("/Script/GameplayStateTreeModule.StateTreeAIComponentSchema"),
		TEXT("/Script/GameplayInteractionsModule.GameplayInteractionStateTreeSchema"),
		TEXT("/Script/MassAIBehavior.MassStateTreeSchema"),
		TEXT("/Script/GameplayCameras.CameraDirectorStateTreeSchema"),
		TEXT("/Script/UAFStateTree.StateTreeAnimNextSchema"),
	};

	for (const TCHAR* SchemaPath : SchemaPaths)
	{
		if (UClass* Class = StaticLoadClass(UStateTreeSchema::StaticClass(), nullptr, SchemaPath))
		{
			for (const FString& SearchName : SearchNames)
			{
				if (Class->GetName().Equals(SearchName, ESearchCase::IgnoreCase))
				{
					return Class;
				}
			}
		}
	}

	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf(UStateTreeSchema::StaticClass())) continue;
		if (Class->HasAnyClassFlags(CLASS_Abstract)) continue;
		if (Class == UStateTreeSchema::StaticClass()) continue;

		for (const FString& SearchName : SearchNames)
		{
			if (Class->GetName().Equals(SearchName, ESearchCase::IgnoreCase))
			{
				return Class;
			}
		}
	}

	return nullptr;
}

FString NormalizeSTTypeToken(FString Value)
{
	Value = Value.TrimStartAndEnd();
	Value.RemoveFromStart(TEXT("class "));
	Value.RemoveFromStart(TEXT("struct "));
	Value.RemoveFromStart(TEXT("BlueprintGeneratedClass "));
	Value.RemoveFromStart(TEXT("ScriptStruct "));
	Value.RemoveFromStart(TEXT("Class "));
	Value.RemoveFromStart(TEXT("Object "));
	Value.RemoveFromEnd(TEXT("_C"));

	int32 DotIndex = INDEX_NONE;
	if (Value.FindLastChar(TEXT('.'), DotIndex))
	{
		Value = Value.Mid(DotIndex + 1);
	}

	int32 SlashIndex = INDEX_NONE;
	if (Value.FindLastChar(TEXT('/'), SlashIndex))
	{
		Value = Value.Mid(SlashIndex + 1);
	}

	Value.RemoveFromEnd(TEXT("'"));
	Value.RemoveFromStart(TEXT("'"));
	return Value;
}

bool STTypeMatches(const UStruct* Struct, const FString& Query)
{
	if (!Struct || Query.IsEmpty())
	{
		return false;
	}

	const FString StructName = Struct->GetName();
	const FString StructPath = Struct->GetPathName();
	const FString NormalizedQuery = NormalizeSTTypeToken(Query);
	const FString NormalizedStructName = NormalizeSTTypeToken(StructName);

	if (StructName.Equals(Query, ESearchCase::IgnoreCase) ||
		StructPath.Equals(Query, ESearchCase::IgnoreCase) ||
		NormalizedStructName.Equals(NormalizedQuery, ESearchCase::IgnoreCase))
	{
		return true;
	}

	if (!Struct->GetMetaData(TEXT("DisplayName")).IsEmpty() &&
		Struct->GetMetaData(TEXT("DisplayName")).Equals(Query, ESearchCase::IgnoreCase))
	{
		return true;
	}

	return false;
}

bool STTypeContains(const UStruct* Struct, const FString& Query)
{
	if (!Struct || Query.IsEmpty())
	{
		return false;
	}

	const FString NormalizedQuery = NormalizeSTTypeToken(Query);
	return NormalizeSTTypeToken(Struct->GetName()).Contains(NormalizedQuery, ESearchCase::IgnoreCase) ||
		Struct->GetPathName().Contains(Query, ESearchCase::IgnoreCase);
}

bool IsUsableSTNativeNode(const UScriptStruct* Struct, const UScriptStruct* BaseStruct, const UStateTreeSchema* Schema)
{
	if (!Struct || !BaseStruct)
	{
		return false;
	}
	if (Struct == BaseStruct || Struct == FStateTreeNodeBase::StaticStruct())
	{
		return false;
	}
	if (!Struct->IsChildOf(BaseStruct) || Struct->HasMetaData(TEXT("Hidden")))
	{
		return false;
	}
	return !Schema || Schema->IsStructAllowed(Struct);
}

bool IsUsableSTBlueprintNode(UClass* Class, const UClass* BaseClass, const UStateTreeSchema* Schema)
{
	if (!Class || !BaseClass)
	{
		return false;
	}
	if (Class == BaseClass || !Class->IsChildOf(BaseClass))
	{
		return false;
	}
	if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Hidden | CLASS_HideDropDown) || Class->HasMetaData(TEXT("Hidden")))
	{
		return false;
	}
	return !Schema || Schema->IsClassAllowed(Class);
}

void AppendNativeSTType(sol::state_view Lua, sol::table Result, int32& Idx, TSet<const UScriptStruct*>& SeenStructs, const UScriptStruct* Struct)
{
	if (!Struct || SeenStructs.Contains(Struct))
	{
		return;
	}

	SeenStructs.Add(Struct);
	sol::table E = Lua.create_table();
	E["name"] = TCHAR_TO_UTF8(*Struct->GetName());
	E["kind"] = "native";
	E["path"] = TCHAR_TO_UTF8(*Struct->GetPathName());
	FString Desc;
	if (Struct->HasMetaData(TEXT("DisplayName")))
	{
		Desc = Struct->GetMetaData(TEXT("DisplayName"));
	}
	if (!Desc.IsEmpty())
	{
		E["display_name"] = TCHAR_TO_UTF8(*Desc);
	}
	Result[Idx++] = E;
}

void AppendBlueprintSTType(sol::state_view Lua, sol::table Result, int32& Idx, TSet<const UClass*>& SeenClasses, UClass* Class)
{
	if (!Class || SeenClasses.Contains(Class))
	{
		return;
	}

	SeenClasses.Add(Class);
	sol::table E = Lua.create_table();
	E["name"] = TCHAR_TO_UTF8(*Class->GetName());
	E["kind"] = "blueprint";
	E["class"] = TCHAR_TO_UTF8(*Class->GetPathName());
	E["path"] = TCHAR_TO_UTF8(*Class->GetPathName());
	FString Desc;
	if (Class->HasMetaData(TEXT("DisplayName")))
	{
		Desc = Class->GetMetaData(TEXT("DisplayName"));
	}
	if (!Desc.IsEmpty())
	{
		E["display_name"] = TCHAR_TO_UTF8(*Desc);
	}
	Result[Idx++] = E;
}

FResolvedSTNodeType FindSTNodeType(const FString& TypeName, const UScriptStruct* NativeBase, const UClass* BlueprintBase, const UStateTreeSchema* Schema)
{
	FResolvedSTNodeType Fallback;

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	TSharedPtr<FStateTreeNodeClassCache> ClassCache = FStateTreeEditorModule::GetModule().GetNodeClassCache();
#else
	// Pre-5.6: FStateTreeEditorModule has no static GetModule(); fetch via FModuleManager.
	FStateTreeEditorModule& StateTreeEditorModule = FModuleManager::LoadModuleChecked<FStateTreeEditorModule>(TEXT("StateTreeEditorModule"));
	TSharedPtr<FStateTreeNodeClassCache> ClassCache = StateTreeEditorModule.GetNodeClassCache();
#endif
	if (ClassCache.IsValid())
	{
		TArray<TSharedPtr<FStateTreeNodeClassData>> NativeNodes;
		ClassCache->GetScripStructs(NativeBase, NativeNodes);
		for (const TSharedPtr<FStateTreeNodeClassData>& Data : NativeNodes)
		{
			const UScriptStruct* Struct = Data.IsValid() ? Data->GetScriptStruct(true) : nullptr;
			if (!IsUsableSTNativeNode(Struct, NativeBase, Schema))
			{
				continue;
			}
			if (STTypeMatches(Struct, TypeName))
			{
				return { Struct, nullptr };
			}
			if (!Fallback.IsValid() && STTypeContains(Struct, TypeName))
			{
				Fallback.ScriptStruct = Struct;
			}
		}

		TArray<TSharedPtr<FStateTreeNodeClassData>> BlueprintNodes;
		ClassCache->GetClasses(BlueprintBase, BlueprintNodes);
		for (const TSharedPtr<FStateTreeNodeClassData>& Data : BlueprintNodes)
		{
			UClass* Class = Data.IsValid() ? Data->GetClass(true) : nullptr;
			if (!IsUsableSTBlueprintNode(Class, BlueprintBase, Schema))
			{
				continue;
			}
			if (STTypeMatches(Class, TypeName))
			{
				return { nullptr, Class };
			}
			if (!Fallback.IsValid() && STTypeContains(Class, TypeName))
			{
				Fallback.BlueprintClass = Class;
			}
		}
	}

	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		UScriptStruct* Struct = *It;
		if (!IsUsableSTNativeNode(Struct, NativeBase, Schema))
		{
			continue;
		}
		if (STTypeMatches(Struct, TypeName))
		{
			return { Struct, nullptr };
		}
		if (!Fallback.IsValid() && STTypeContains(Struct, TypeName))
		{
			Fallback.ScriptStruct = Struct;
		}
	}

	return Fallback;
}

const UScriptStruct* FindSTPropertyFunctionStruct(const FString& TypeName)
{
	TArray<FString> Search;
	Search.Add(TypeName);
	if (!TypeName.StartsWith(TEXT("F"))) Search.Add(TEXT("F") + TypeName);
	if (!TypeName.Contains(TEXT("StateTree")))
	{
		Search.Add(TEXT("FStateTree") + TypeName);
		Search.Add(TEXT("FStateTree") + TypeName + TEXT("PropertyFunction"));
	}

	const UScriptStruct* BaseStruct = FStateTreePropertyFunctionBase::StaticStruct();
	const UScriptStruct* CommonBaseStruct = FStateTreePropertyFunctionCommonBase::StaticStruct();
	const UScriptStruct* Fallback = nullptr;

	for (TObjectIterator<UScriptStruct> It; It; ++It)
	{
		UScriptStruct* S = *It;
		if (!S->IsChildOf(BaseStruct)) continue;
		if (S == BaseStruct || S == CommonBaseStruct) continue;
		if (S->HasMetaData(TEXT("Hidden"))) continue;

		const FString SName = S->GetName();
		for (const FString& Q : Search)
		{
			if (SName.Equals(Q, ESearchCase::IgnoreCase)) return S;
		}
		if (!Fallback && SName.Contains(TypeName, ESearchCase::IgnoreCase))
			Fallback = S;
	}
	return Fallback;
}

const FProperty* FindPropertyFunctionOutputProperty(const UScriptStruct* FunctionStruct, const FString& OutputPropertyName, FString& OutError)
{
	if (!FunctionStruct || !FunctionStruct->IsChildOf(FStateTreePropertyFunctionBase::StaticStruct()))
	{
		OutError = TEXT("not a StateTree property-function struct");
		return nullptr;
	}

	FInstancedStruct TempFunction;
	TempFunction.InitializeAs(FunctionStruct);
	const FStateTreePropertyFunctionBase* Function = TempFunction.GetPtr<FStateTreePropertyFunctionBase>();
	const UStruct* InstanceStruct = Function ? Function->GetInstanceDataType() : nullptr;
	if (!InstanceStruct)
	{
		OutError = FString::Printf(TEXT("property function '%s' has no instance-data struct"), *FunctionStruct->GetName());
		return nullptr;
	}

	if (!OutputPropertyName.IsEmpty())
	{
		if (const FProperty* Property = NeoLuaProperty::FindPropertyByName(const_cast<UStruct*>(InstanceStruct), OutputPropertyName))
		{
			return Property;
		}
		OutError = FString::Printf(TEXT("output_property '%s' not found on %s"), *OutputPropertyName, *InstanceStruct->GetName());
		return nullptr;
	}

	if (const FProperty* Property = UE::StateTree::GetStructSingleOutputProperty(*InstanceStruct))
	{
		return Property;
	}

	OutError = FString::Printf(TEXT("could not infer output property for %s; pass output_property explicitly"), *FunctionStruct->GetName());
	return nullptr;
}

EStateTreeStateType ParseStateType(const FString& T)
{
	if (T.Equals(TEXT("Group"), ESearchCase::IgnoreCase)) return EStateTreeStateType::Group;
	if (T.Equals(TEXT("Linked"), ESearchCase::IgnoreCase)) return EStateTreeStateType::Linked;
	if (T.Equals(TEXT("LinkedAsset"), ESearchCase::IgnoreCase)) return EStateTreeStateType::LinkedAsset;
	if (T.Equals(TEXT("Subtree"), ESearchCase::IgnoreCase)) return EStateTreeStateType::Subtree;
	return EStateTreeStateType::State;
}

bool SchemaAllowsStateType(const UStateTreeEditorData* ED, EStateTreeStateType StateType, FString& OutError)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (ED && ED->Schema && !ED->Schema->IsStateTypeAllowed(StateType))
	{
		OutError = FString::Printf(TEXT("schema '%s' does not allow state type '%s'"),
			*ED->Schema->GetClass()->GetName(),
			*UEnum::GetValueAsString(StateType));
		return false;
	}
#else
	(void)ED;
	(void)StateType;
	(void)OutError;
#endif
	return true;
}

bool StateTypeUsesPredefinedSelection(EStateTreeStateType StateType)
{
	return StateType == EStateTreeStateType::Linked || StateType == EStateTreeStateType::LinkedAsset;
}

EStateTreeStateSelectionBehavior ParseSelBehavior(const FString& B)
{
	if (B.Equals(TEXT("None"), ESearchCase::IgnoreCase)) return EStateTreeStateSelectionBehavior::None;
	if (B.Equals(TEXT("TryEnterState"), ESearchCase::IgnoreCase) || B.Equals(TEXT("TryEnter"), ESearchCase::IgnoreCase))
		return EStateTreeStateSelectionBehavior::TryEnterState;
	// Check weighted-by-utility BEFORE generic "Random" and "Utility" checks
	if (B.Contains(TEXT("RandomWeighted")) || B.Contains(TEXT("WeightedByUtility")) ||
		B.Equals(TEXT("TrySelectChildrenAtRandomWeightedByUtility"), ESearchCase::IgnoreCase))
		return EStateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility;
	if (B.Equals(TEXT("Random"), ESearchCase::IgnoreCase) || B.Equals(TEXT("TrySelectChildrenAtRandom"), ESearchCase::IgnoreCase))
		return EStateTreeStateSelectionBehavior::TrySelectChildrenAtRandom;
	if (B.Contains(TEXT("Utility")) || B.Equals(TEXT("TrySelectChildrenWithHighestUtility"), ESearchCase::IgnoreCase))
		return EStateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
	if (B.Contains(TEXT("Transition")) || B.Equals(TEXT("TryFollowTransitions"), ESearchCase::IgnoreCase))
		return EStateTreeStateSelectionBehavior::TryFollowTransitions;
	return EStateTreeStateSelectionBehavior::TrySelectChildrenInOrder;
}

bool SchemaAllowsStateSelection(const UStateTreeEditorData* ED, EStateTreeStateSelectionBehavior SelectionBehavior, FString& OutError)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	if (ED && ED->Schema && !ED->Schema->IsStateSelectionAllowed(SelectionBehavior))
	{
		OutError = FString::Printf(TEXT("schema '%s' does not allow state selection behavior '%s'"),
			*ED->Schema->GetClass()->GetName(),
			*UEnum::GetValueAsString(SelectionBehavior));
		return false;
	}
#else
	(void)ED;
	(void)SelectionBehavior;
	(void)OutError;
#endif
	return true;
}

EStateTreeTransitionTrigger ParseTrigger(const FString& T)
{
	if (T.Equals(TEXT("OnStateSucceeded"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Succeeded"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionTrigger::OnStateSucceeded;
	if (T.Equals(TEXT("OnStateFailed"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Failed"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionTrigger::OnStateFailed;
	if (T.Equals(TEXT("OnTick"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Tick"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionTrigger::OnTick;
	if (T.Equals(TEXT("OnEvent"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Event"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionTrigger::OnEvent;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (T.Equals(TEXT("OnDelegate"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Delegate"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionTrigger::OnDelegate;
#endif
	return EStateTreeTransitionTrigger::OnStateCompleted;
}

EStateTreeTransitionType ParseTransType(const FString& T)
{
	if (T.Equals(TEXT("Succeeded"), ESearchCase::IgnoreCase)) return EStateTreeTransitionType::Succeeded;
	if (T.Equals(TEXT("Failed"), ESearchCase::IgnoreCase)) return EStateTreeTransitionType::Failed;
	if (T.Equals(TEXT("NextSelectableState"), ESearchCase::IgnoreCase) || T.Equals(TEXT("NextSelectable"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionType::NextSelectableState;
	if (T.Equals(TEXT("NextState"), ESearchCase::IgnoreCase) || T.Equals(TEXT("Next"), ESearchCase::IgnoreCase))
		return EStateTreeTransitionType::NextState;
	if (T.Equals(TEXT("None"), ESearchCase::IgnoreCase)) return EStateTreeTransitionType::None;
	return EStateTreeTransitionType::GotoState;
}

EStateTreeTransitionPriority ParsePriority(const FString& P)
{
	if (P.Equals(TEXT("Low"), ESearchCase::IgnoreCase)) return EStateTreeTransitionPriority::Low;
	if (P.Equals(TEXT("Medium"), ESearchCase::IgnoreCase)) return EStateTreeTransitionPriority::Medium;
	if (P.Equals(TEXT("High"), ESearchCase::IgnoreCase)) return EStateTreeTransitionPriority::High;
	if (P.Equals(TEXT("Critical"), ESearchCase::IgnoreCase)) return EStateTreeTransitionPriority::Critical;
	return EStateTreeTransitionPriority::Normal;
}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
EStateTreeTaskCompletionType ParseTasksCompletion(const FString& C)
{
	if (C.Equals(TEXT("All"), ESearchCase::IgnoreCase)) return EStateTreeTaskCompletionType::All;
	return EStateTreeTaskCompletionType::Any;
}

bool SchemaAllowsTasksCompletion(const UStateTreeEditorData* ED, FString& OutError)
{
	if (ED && ED->Schema && !ED->Schema->AllowTasksCompletion())
	{
		OutError = FString::Printf(TEXT("schema '%s' does not allow state tasks_completion overrides"),
			*ED->Schema->GetClass()->GetName());
		return false;
	}
	return true;
}
#endif

bool StateTreeUsesSingleTask(const UStateTreeEditorData* ED)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	return ED && ED->Schema && !ED->Schema->AllowMultipleTasks();
#else
	return false;
#endif
}

int32 GetStateTaskCount(const UStateTreeEditorData* ED, const UStateTreeState* State)
{
	if (!State)
	{
		return 0;
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (StateTreeUsesSingleTask(ED))
	{
		return State->SingleTask.Node.IsValid() ? 1 : 0;
	}
#endif

	return State->Tasks.Num();
}

FStateTreeEditorNode* FindStateTaskNode(UStateTreeEditorData* ED, UStateTreeState* State, int32 Index)
{
	if (!State || Index < 0)
	{
		return nullptr;
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (StateTreeUsesSingleTask(ED))
	{
		return (Index == 0 && State->SingleTask.Node.IsValid()) ? &State->SingleTask : nullptr;
	}
#endif

	return State->Tasks.IsValidIndex(Index) ? &State->Tasks[Index] : nullptr;
}

const FStateTreeEditorNode* FindStateTaskNode(const UStateTreeEditorData* ED, const UStateTreeState* State, int32 Index)
{
	if (!State || Index < 0)
	{
		return nullptr;
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (StateTreeUsesSingleTask(ED))
	{
		return (Index == 0 && State->SingleTask.Node.IsValid()) ? &State->SingleTask : nullptr;
	}
#endif

	return State->Tasks.IsValidIndex(Index) ? &State->Tasks[Index] : nullptr;
}

void InitEditorNode(FStateTreeEditorNode& Node, const UScriptStruct* Struct)
{
	Node.ID = FGuid::NewGuid();
	Node.Node.InitializeAs(Struct);
	if (const FStateTreeNodeBase* Base = Node.Node.GetPtr<FStateTreeNodeBase>())
	{
		if (const UScriptStruct* InstType = Cast<const UScriptStruct>(Base->GetInstanceDataType()))
			Node.Instance.InitializeAs(InstType);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		if (const UScriptStruct* RTType = Cast<const UScriptStruct>(Base->GetExecutionRuntimeDataType()))
			Node.ExecutionRuntimeData.InitializeAs(RTType);
#endif
	}
}

bool InitEditorNode(FStateTreeEditorNode& Node, const FResolvedSTNodeType& NodeType, UObject* Outer)
{
	if (NodeType.ScriptStruct)
	{
		InitEditorNode(Node, NodeType.ScriptStruct);
		return true;
	}

	UClass* Class = NodeType.BlueprintClass;
	if (!Class || !Outer)
	{
		return false;
	}

	Node.ID = FGuid::NewGuid();
	if (Class->IsChildOf(UStateTreeTaskBlueprintBase::StaticClass()))
	{
		Node.Node.InitializeAs(FStateTreeBlueprintTaskWrapper::StaticStruct());
		FStateTreeBlueprintTaskWrapper& Task = Node.Node.GetMutable<FStateTreeBlueprintTaskWrapper>();
		Task.TaskClass = Class;
	}
	else if (Class->IsChildOf(UStateTreeEvaluatorBlueprintBase::StaticClass()))
	{
		Node.Node.InitializeAs(FStateTreeBlueprintEvaluatorWrapper::StaticStruct());
		FStateTreeBlueprintEvaluatorWrapper& Eval = Node.Node.GetMutable<FStateTreeBlueprintEvaluatorWrapper>();
		Eval.EvaluatorClass = Class;
	}
	else if (Class->IsChildOf(UStateTreeConditionBlueprintBase::StaticClass()))
	{
		Node.Node.InitializeAs(FStateTreeBlueprintConditionWrapper::StaticStruct());
		FStateTreeBlueprintConditionWrapper& Cond = Node.Node.GetMutable<FStateTreeBlueprintConditionWrapper>();
		Cond.ConditionClass = Class;
	}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	else if (Class->IsChildOf(UStateTreeConsiderationBlueprintBase::StaticClass()))
	{
		Node.Node.InitializeAs(FStateTreeBlueprintConsiderationWrapper::StaticStruct());
		FStateTreeBlueprintConsiderationWrapper& Consideration = Node.Node.GetMutable<FStateTreeBlueprintConsiderationWrapper>();
		Consideration.ConsiderationClass = Class;
	}
#endif // ENGINE_MINOR_VERSION >= 7 (UStateTreeConsiderationBlueprintBase added in 5.7)
	else
	{
		return false;
	}

	Node.InstanceObject = NewObject<UObject>(Outer, Class, NAME_None, RF_Transactional);
	return true;
}

void FillEditorNodeTypeFields(sol::table& Entry, const FStateTreeEditorNode& Node)
{
	const UScriptStruct* ScriptStruct = Node.Node.GetScriptStruct();
	if (Node.InstanceObject)
	{
		UClass* InstanceClass = Node.InstanceObject->GetClass();
		Entry["type"] = TCHAR_TO_UTF8(*InstanceClass->GetName());
		Entry["kind"] = "blueprint";
		Entry["class"] = TCHAR_TO_UTF8(*InstanceClass->GetPathName());
		Entry["wrapper"] = ScriptStruct ? TCHAR_TO_UTF8(*ScriptStruct->GetName()) : "Unknown";
		return;
	}

	Entry["type"] = ScriptStruct ? TCHAR_TO_UTF8(*ScriptStruct->GetName()) : "Unknown";
	Entry["kind"] = "native";
}

void CollectStatesRecursive(const UStateTreeEditorData* ED, UStateTreeState* State, sol::state_view& Lua, sol::table& Result, int32& Idx)
{
	if (!State) return;
	sol::table Entry = Lua.create_table();
	Entry["name"] = TCHAR_TO_UTF8(*State->Name.ToString());
	Entry["type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->Type));
	Entry["enabled"] = State->bEnabled;
	Entry["selection_behavior"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->SelectionBehavior));
	Entry["tasks"] = GetStateTaskCount(ED, State);
	Entry["transitions"] = State->Transitions.Num();
	Entry["enter_conditions"] = State->EnterConditions.Num();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	Entry["considerations"] = State->Considerations.Num();
#endif // ENGINE_MINOR_VERSION >= 5
	Entry["children"] = State->Children.Num();
	Entry["tag"] = State->Tag.IsValid() ? TCHAR_TO_UTF8(*State->Tag.ToString()) : "";
	Entry["tag_valid"] = State->Tag.IsValid();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	if (!State->Description.IsEmpty())
		Entry["description"] = TCHAR_TO_UTF8(*State->Description);
#endif
	if (State->Weight != 1.0f)
		Entry["weight"] = State->Weight;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	if (State->bHasCustomTickRate)
		Entry["custom_tick_rate"] = State->CustomTickRate;
#endif
	if (State->bHasRequiredEventToEnter && State->RequiredEventToEnter.IsValid())
	{
		sol::table Req = Lua.create_table();
		Req["tag"] = TCHAR_TO_UTF8(*State->RequiredEventToEnter.Tag.ToString());
		Req["tag_valid"] = State->RequiredEventToEnter.Tag.IsValid();
		Req["payload_struct"] = State->RequiredEventToEnter.PayloadStruct ? TCHAR_TO_UTF8(*State->RequiredEventToEnter.PayloadStruct->GetPathName()) : "";
		Req["consume_on_select"] = State->RequiredEventToEnter.bConsumeEventOnSelect;
		Entry["required_event"] = Req;
	}
	Entry["check_prerequisites_for_child"] = State->bCheckPrerequisitesWhenActivatingChildDirectly;
	if (State->Type == EStateTreeStateType::LinkedAsset)
	{
		Entry["linked_asset"] = State->LinkedAsset ? TCHAR_TO_UTF8(*State->LinkedAsset->GetPathName()) : "";
	}
	if (State->Type == EStateTreeStateType::Linked || State->Type == EStateTreeStateType::LinkedAsset)
	{
		Entry["linked_subtree"] = TCHAR_TO_UTF8(*State->LinkedSubtree.Name.ToString());
		Entry["linked_subtree_id"] = TCHAR_TO_UTF8(*State->LinkedSubtree.ID.ToString());
	}
	if (State->Parent)
		Entry["parent"] = TCHAR_TO_UTF8(*State->Parent->Name.ToString());
	Entry["id"] = TCHAR_TO_UTF8(*State->ID.ToString());
	Result[Idx++] = Entry;
	for (UStateTreeState* Child : State->Children)
		CollectStatesRecursive(ED, Child, Lua, Result, Idx);
}

/** Run engine's editor-data safety net after structural mutations. */
void StateTreeFinalize(UStateTree* ST)
{
	if (!ST) return;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	UStateTreeEditingSubsystem::ValidateStateTree(ST);
#endif
	ST->MarkPackageDirty();
}

bool CompileST(UStateTree* ST, FString& OutMsg)
{
	FStateTreeCompilerLog Log;
	FStateTreeCompiler Compiler(Log);
	bool bOK = Compiler.Compile(*ST);

	// Pull actionable diagnostics from the tokenized log so users see what went wrong
	// without chasing the Output Log. Cap length so a deluge of messages doesn't
	// flood the session transcript.
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	TArray<TSharedRef<FTokenizedMessage>> Messages = Log.ToTokenizedMessages();
#else
	// Pre-5.6: FStateTreeCompilerLog::ToTokenizedMessages not exposed. Compile result alone
	// drives bOK; we just skip the detailed diagnostics.
	TArray<TSharedRef<FTokenizedMessage>> Messages;
#endif
	if (Messages.Num() == 0)
	{
		OutMsg = bOK ? TEXT("Compile OK") : TEXT("Compile FAILED");
		return bOK;
	}

	FString Header = bOK ? TEXT("Compile OK") : TEXT("Compile FAILED");
	TArray<FString> Lines;
	Lines.Reserve(Messages.Num());
	const int32 MaxLines = 32;
	for (const TSharedRef<FTokenizedMessage>& Msg : Messages)
	{
		const TCHAR* SeverityStr = TEXT("Info");
		switch (Msg->GetSeverity())
		{
		case EMessageSeverity::Error:          SeverityStr = TEXT("Error"); break;
		case EMessageSeverity::PerformanceWarning:
		case EMessageSeverity::Warning:        SeverityStr = TEXT("Warning"); break;
		default:                               SeverityStr = TEXT("Info"); break;
		}
		FString Body = Msg->ToText().ToString();
		Body = Body.Replace(TEXT("\r"), TEXT(" ")).Replace(TEXT("\n"), TEXT(" "));
		Lines.Add(FString::Printf(TEXT("  [%s] %s"), SeverityStr, *Body));
		if (Lines.Num() >= MaxLines)
		{
			Lines.Add(FString::Printf(TEXT("  ... (%d more messages)"), Messages.Num() - MaxLines));
			break;
		}
	}
	OutMsg = Header + TEXT("\n") + FString::Join(Lines, TEXT("\n"));
	return bOK;
}

/** Parse an operand string including 'Multiply'. */
bool ParseExpressionOperand(const FString& Text, EStateTreeExpressionOperand& Out)
{
	if (Text.Equals(TEXT("And"),      ESearchCase::IgnoreCase)) { Out = EStateTreeExpressionOperand::And;      return true; }
	if (Text.Equals(TEXT("Or"),       ESearchCase::IgnoreCase)) { Out = EStateTreeExpressionOperand::Or;       return true; }
	if (Text.Equals(TEXT("Copy"),     ESearchCase::IgnoreCase)) { Out = EStateTreeExpressionOperand::Copy;     return true; }
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
	if (Text.Equals(TEXT("Multiply"), ESearchCase::IgnoreCase)) { Out = EStateTreeExpressionOperand::Multiply; return true; }
#endif
	return false;
}

/** Apply a Lua payload to an FStateTreeEventDesc. Accepts a bare tag string OR a table
 *  {tag=..., payload_struct="/Script/Path.Name", consume_on_select=bool}. */
bool ApplyEventDescFromLua(FStateTreeEventDesc& OutDesc, const sol::object& Value, FString& OutError)
{
	if (Value.is<std::string>())
	{
		FString TagStr = NeoLuaStr::ToFString(Value.as<std::string>());
		if (TagStr.Equals(TEXT("none"), ESearchCase::IgnoreCase) || TagStr.Equals(TEXT("clear"), ESearchCase::IgnoreCase) || TagStr.IsEmpty())
		{
			OutDesc = FStateTreeEventDesc();
			return true;
		}
		OutDesc.Tag = FGameplayTag::RequestGameplayTag(::FName(*TagStr), false);
		if (!OutDesc.Tag.IsValid())
		{
			OutError = FString::Printf(TEXT("gameplay tag '%s' is not registered"), *TagStr);
			return false;
		}
		return true;
	}
	if (!Value.is<sol::table>())
	{
		OutError = TEXT("event payload must be a string tag or a table");
		return false;
	}
	sol::table T = Value.as<sol::table>();

	std::string TagStrU8 = T.get_or<std::string>("tag", "");
	if (!TagStrU8.empty())
	{
		FString TagStr = NeoLuaStr::ToFString(TagStrU8);
		OutDesc.Tag = FGameplayTag::RequestGameplayTag(::FName(*TagStr), false);
		if (!OutDesc.Tag.IsValid())
		{
			OutError = FString::Printf(TEXT("gameplay tag '%s' is not registered"), *TagStr);
			return false;
		}
	}

	std::string PayloadU8 = T.get_or<std::string>("payload_struct", "");
	if (!PayloadU8.empty())
	{
		FString PayloadPath = NeoLuaStr::ToFString(PayloadU8);
		UScriptStruct* PayloadStruct = FindObject<UScriptStruct>(nullptr, *PayloadPath);
		if (!PayloadStruct)
		{
			FString Candidate = PayloadPath.StartsWith(TEXT("F")) ? PayloadPath : FString::Printf(TEXT("F%s"), *PayloadPath);
			for (TObjectIterator<UScriptStruct> It; It; ++It)
			{
				if (It->GetName().Equals(PayloadPath, ESearchCase::IgnoreCase) || It->GetName().Equals(Candidate, ESearchCase::IgnoreCase))
				{
					PayloadStruct = *It;
					break;
				}
			}
		}
		if (!PayloadStruct)
		{
			OutError = FString::Printf(TEXT("could not resolve payload_struct '%s'"), *PayloadPath);
			return false;
		}
		OutDesc.PayloadStruct = PayloadStruct;
	}

	sol::optional<bool> ConsumeOpt = T.get<sol::optional<bool>>("consume_on_select");
	if (ConsumeOpt.has_value())
	{
		OutDesc.bConsumeEventOnSelect = ConsumeOpt.value();
	}
	return true;
}

/** Find an editor node by state name, node type, and index */
FStateTreeEditorNode* FindEditorNodeInST(UStateTreeEditorData* ED, const FString& StateName, const FString& NodeType, int32 Index)
{
	if (!ED || NodeType.IsEmpty()) return nullptr;

	if (NodeType.Equals(TEXT("evaluator"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < ED->Evaluators.Num())
			return &ED->Evaluators[Index];
		return nullptr;
	}
	if (NodeType.Equals(TEXT("global_task"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < ED->GlobalTasks.Num())
			return &ED->GlobalTasks[Index];
		return nullptr;
	}

	UStateTreeState* State = FindStateInEditor(ED, StateName);
	if (!State) return nullptr;

	if (NodeType.Equals(TEXT("task"), ESearchCase::IgnoreCase))
	{
		return FindStateTaskNode(ED, State, Index);
	}
	else if (NodeType.Equals(TEXT("condition"), ESearchCase::IgnoreCase) || NodeType.Equals(TEXT("enter_condition"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < State->EnterConditions.Num())
			return &State->EnterConditions[Index];
	}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	else if (NodeType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < State->Considerations.Num())
			return &State->Considerations[Index];
	}
#endif // ENGINE_MINOR_VERSION >= 5
	return nullptr;
}

FStateTreeEditorNode* FindTransitionConditionNodeInST(UStateTreeEditorData* ED, const FString& StateName, int32 TransitionIndex, int32 ConditionIndex)
{
	UStateTreeState* State = FindStateInEditor(ED, StateName);
	if (!State) return nullptr;
	if (!State->Transitions.IsValidIndex(TransitionIndex)) return nullptr;
	FStateTreeTransition& Transition = State->Transitions[TransitionIndex];
	if (!Transition.Conditions.IsValidIndex(ConditionIndex)) return nullptr;
	return &Transition.Conditions[ConditionIndex];
}

FStateTreeEditorNode* FindPropertyFunctionNodeInST(UStateTreeEditorData* ED, int32 Index)
{
	if (!ED) return nullptr;
	FStateTreeEditorPropertyBindings* Bindings = ED->GetPropertyEditorBindings();
	if (!Bindings) return nullptr;

	int32 FunctionIndex = 0;
	for (FStateTreePropertyPathBinding& Binding : Bindings->GetMutableBindings())
	{
		FStructView FunctionNodeView = Binding.GetMutablePropertyFunctionNode();
		if (!FunctionNodeView.IsValid()) continue;
		FStateTreeEditorNode* Node = FunctionNodeView.GetPtr<FStateTreeEditorNode>();
		if (!Node) continue;
		if (FunctionIndex == Index)
		{
			return Node;
		}
		++FunctionIndex;
	}
	return nullptr;
}

	void AppendPropertyRow(sol::state_view& Lua, sol::table& Result, int32& Idx,
		const FString& Area, const FString& Name, const FString& CppType,
		bool bReadableAsSource, bool bWritableAsTarget, bool bEditable,
		const FString& Category = FString(), const FString& Tooltip = FString(), int32 ArrayDim = 1,
		const FString& CurrentValue = FString())
	{
		sol::table E = Lua.create_table();
		E["name"] = TCHAR_TO_UTF8(*Name);
		E["cpp_type"] = TCHAR_TO_UTF8(*CppType);
		E["area"] = TCHAR_TO_UTF8(*Area);
	E["readable_as_source"] = bReadableAsSource;
	E["writable_as_target"] = bWritableAsTarget;
	E["editable"] = bEditable;
		E["array_dim"] = ArrayDim;
		if (!Category.IsEmpty()) E["category"] = TCHAR_TO_UTF8(*Category);
		if (!Tooltip.IsEmpty()) E["tooltip"] = TCHAR_TO_UTF8(*Tooltip);
		if (!CurrentValue.IsEmpty()) E["value"] = TCHAR_TO_UTF8(*CurrentValue);
		Result[Idx++] = E;
	}

	void AppendPropertyRowsForStruct(sol::state_view& Lua, sol::table& Result, int32& Idx, const UStruct* Struct, const FString& Area, const void* StructMemory = nullptr)
	{
		if (!Struct) return;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			const FProperty* Property = *It;
		if (!Property) continue;

		const bool bDeprecated = Property->HasAnyPropertyFlags(CPF_Deprecated);
		const bool bTransient = Property->HasAnyPropertyFlags(CPF_Transient);
		const bool bEditConst = Property->HasAnyPropertyFlags(CPF_EditConst);
			const bool bEditable = Property->HasAnyPropertyFlags(CPF_Edit) && !bEditConst && !bDeprecated;
			const bool bReadableAsSource = !bDeprecated && !bTransient;
			const bool bWritableAsTarget = bEditable && !bTransient;
			FString CurrentValue;
			if (StructMemory && bReadableAsSource)
			{
				const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(StructMemory);
				if (ValuePtr)
				{
					Property->ExportTextItem_Direct(CurrentValue, ValuePtr, nullptr, nullptr, PPF_None);
				}
			}

			AppendPropertyRow(
				Lua,
				Result,
				Idx,
			Area,
			Property->GetName(),
			Property->GetCPPType(),
			bReadableAsSource,
			bWritableAsTarget,
				bEditable,
				Property->GetMetaData(TEXT("Category")),
				Property->GetMetaData(TEXT("ToolTip")),
				Property->ArrayDim,
				CurrentValue);
		}
	}

bool ResolveNodeForPropertyList(UStateTreeEditorData* ED, const FString& ListType, const sol::optional<sol::table>& OptsOpt,
	FStateTreeEditorNode*& OutNode, FString& OutLocation, FString& OutError)
{
	OutNode = nullptr;
	OutLocation.Reset();
	OutError.Reset();
	if (!ED)
	{
		OutError = TEXT("EditorData is null");
		return false;
	}
	if (!OptsOpt.has_value())
	{
		OutError = TEXT("options table required");
		return false;
	}

	sol::table Opts = OptsOpt.value();
	const FString StateName = NeoLuaStr::ToFString(Opts.get_or<std::string>("state", ""));
	const int32 Index = Opts.get_or("index", 0);

	if (ListType.Equals(TEXT("evaluator_properties"), ESearchCase::IgnoreCase))
	{
		OutNode = FindEditorNodeInST(ED, FString(), TEXT("evaluator"), Index);
		OutLocation = FString::Printf(TEXT("evaluator[%d]"), Index);
	}
	else if (ListType.Equals(TEXT("property_function_properties"), ESearchCase::IgnoreCase))
	{
		OutNode = FindPropertyFunctionNodeInST(ED, Index);
		OutLocation = FString::Printf(TEXT("property_function[%d]"), Index);
	}
	else if (ListType.Equals(TEXT("global_task_properties"), ESearchCase::IgnoreCase))
	{
		OutNode = FindEditorNodeInST(ED, FString(), TEXT("global_task"), Index);
		OutLocation = FString::Printf(TEXT("global_task[%d]"), Index);
	}
	else if (ListType.Equals(TEXT("transition_condition_properties"), ESearchCase::IgnoreCase))
	{
		if (StateName.IsEmpty())
		{
			OutError = TEXT("transition_condition_properties requires state");
			return false;
		}
		const int32 TransitionIndex = Opts.get_or("transition_index", 0);
		const int32 ConditionIndex = Opts.get_or("condition_index", Index);
		OutNode = FindTransitionConditionNodeInST(ED, StateName, TransitionIndex, ConditionIndex);
		OutLocation = FString::Printf(TEXT("transition_condition[%d] on transition[%d] in state %s"), ConditionIndex, TransitionIndex, *StateName);
	}
	else
	{
		if (StateName.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s requires state"), *ListType);
			return false;
		}

		FString NodeType;
		if (ListType.Equals(TEXT("task_properties"), ESearchCase::IgnoreCase))
		{
			NodeType = TEXT("task");
		}
		else if (ListType.Equals(TEXT("condition_properties"), ESearchCase::IgnoreCase) ||
			ListType.Equals(TEXT("enter_condition_properties"), ESearchCase::IgnoreCase))
		{
			NodeType = TEXT("condition");
		}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		else if (ListType.Equals(TEXT("consideration_properties"), ESearchCase::IgnoreCase))
		{
			NodeType = TEXT("consideration");
		}
#endif
		else
		{
			OutError = FString::Printf(TEXT("unknown property list '%s'"), *ListType);
			return false;
		}

		OutNode = FindEditorNodeInST(ED, StateName, NodeType, Index);
		OutLocation = FString::Printf(TEXT("%s[%d] in state %s"), *NodeType, Index, *StateName);
	}

	if (!OutNode)
	{
		OutError = FString::Printf(TEXT("node not found (%s)"), *OutLocation);
		return false;
	}
	return true;
}

FInstancedPropertyBag* GetParameterBag(UStateTreeEditorData* ED, const FString& StateName, FString& OutError)
{
	if (!ED)
	{
		OutError = TEXT("EditorData is null");
		return nullptr;
	}

	if (StateName.IsEmpty())
	{
		// Global parameters
		FProperty* Prop = ED->GetClass()->FindPropertyByName(TEXT("RootParameterPropertyBag"));
		if (!Prop)
		{
			OutError = TEXT("Could not find RootParameterPropertyBag property on editor data");
			return nullptr;
		}
		void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(ED);
		if (!ValuePtr)
		{
			OutError = TEXT("Could not get RootParameterPropertyBag value pointer");
			return nullptr;
		}
		return static_cast<FInstancedPropertyBag*>(ValuePtr);
	}
	else
	{
		UStateTreeState* State = FindStateInEditor(ED, StateName);
		if (!State)
		{
			OutError = FString::Printf(TEXT("State '%s' not found"), *StateName);
			return nullptr;
		}
		return &State->Parameters.Parameters;
	}
}

const FPropertyBagPropertyDesc* FindPropertyBagDescByName(const UPropertyBag* BagStruct, const FName PropertyName)
{
	if (!BagStruct)
	{
		return nullptr;
	}

	for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
	{
		if (Desc.Name == PropertyName)
		{
			return &Desc;
		}
	}
	return nullptr;
}

bool ExportPropertyBagValue(const FInstancedPropertyBag& Bag, const FName PropertyName, FString& OutValue)
{
	const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
	if (!BagStruct)
	{
		return false;
	}

	const FProperty* Prop = BagStruct->FindPropertyByName(PropertyName);
	const uint8* BagMemory = Bag.GetValue().GetMemory();
	if (!Prop || !BagMemory)
	{
		return false;
	}

	const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(BagMemory);
	if (!ValuePtr)
	{
		return false;
	}

	Prop->ExportTextItem_Direct(OutValue, ValuePtr, nullptr, nullptr, PPF_None);
	return true;
}

bool SetLinkedParameterOverride(UStateTreeState* State, const FString& ParamName, const sol::object& Value, bool bOverride, FString& OutResult)
{
	if (!State)
	{
		OutResult = TEXT("state is null");
		return false;
	}
	if (State->Type != EStateTreeStateType::Linked && State->Type != EStateTreeStateType::LinkedAsset)
	{
		OutResult = TEXT("state is not linked");
		return false;
	}
	if (ParamName.IsEmpty())
	{
		OutResult = TEXT("name required");
		return false;
	}
	if (!State->GetDefaultParameters())
	{
		OutResult = TEXT("linked state has no default parameter bag");
		return false;
	}

	State->UpdateParametersFromLinkedSubtree();
	const UPropertyBag* BagStruct = State->Parameters.Parameters.GetPropertyBagStruct();
	const FPropertyBagPropertyDesc* Desc = FindPropertyBagDescByName(BagStruct, FName(*ParamName));
	if (!Desc)
	{
		OutResult = FString::Printf(TEXT("parameter '%s' not found on linked target"), *ParamName);
		return false;
	}

	if (!bOverride)
	{
		State->SetParametersPropertyOverridden(Desc->ID, false);
		OutResult = FString::Printf(TEXT("%s cleared"), *ParamName);
		return true;
	}

	if (!Value.valid() || Value == sol::lua_nil)
	{
		OutResult = FString::Printf(TEXT("value required when overriding '%s'"), *ParamName);
		return false;
	}

	FString SetError;
	if (!NeoLuaProperty::SetPropertyBagValue(State->Parameters.Parameters, FName(*ParamName), Value, SetError))
	{
		OutResult = FString::Printf(TEXT("%s: %s"), *ParamName, *SetError);
		return false;
	}

	State->SetParametersPropertyOverridden(Desc->ID, true);
	OutResult = FString::Printf(TEXT("%s overridden"), *ParamName);
	return true;
}

/** Try to set a property on a struct instance via reflection, returning true if property was found */
bool TrySetPropertyOnStructInstance(const UScriptStruct* ScriptStruct, uint8* Memory, const FString& PropName, const FString& TextValue, FString& OutResult)
{
	if (!ScriptStruct || !Memory) return false;

		FProperty* Property = NeoLuaProperty::FindPropertyByName(const_cast<UScriptStruct*>(ScriptStruct), PropName);
		if (!Property) return false;
		if (Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient | CPF_EditConst))
		{
			return false;
		}

		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Memory);
	if (!ValuePtr)
	{
		OutResult = FString::Printf(TEXT("  ! %s: could not get value pointer"), *PropName);
		return true;
	}

	NeoLuaProperty::FPropertyValueInput Input;
	Input.StringValue = TextValue;
	Input.bIsString = true;
	FString Error;
	if (NeoLuaProperty::SetPropertyValue(Property, ValuePtr, nullptr, Input, Error))
	{
		OutResult = FString::Printf(TEXT("  = %s -> %s"), *PropName, *TextValue);
	}
	else
	{
		OutResult = FString::Printf(TEXT("  ! %s: failed to set '%s'"), *PropName, *TextValue);
	}
	return true;
}

bool BuildStateTreeBindingTargetPath(const FGuid& StructID, const FString& PropertyPath, FPropertyBindingPath& OutTargetPath, FString& OutError)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	OutTargetPath.SetStructID(StructID);
	if (!OutTargetPath.FromString(PropertyPath))
	{
		OutError = FString::Printf(TEXT("invalid property path '%s'"), *PropertyPath);
		return false;
	}
	return true;
#else
	(void)StructID;
	(void)PropertyPath;
	(void)OutTargetPath;
	OutError = TEXT("not supported in UE 5.5 (requires 5.6+)");
	return false;
#endif
}

bool TryRemoveStateTreeParameter(FInstancedPropertyBag* Bag, FName ParamName, FString& OutError)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	const EPropertyBagAlterationResult Result = Bag->RemovePropertyByName(ParamName);
	if (Result == EPropertyBagAlterationResult::Success)
	{
		return true;
	}

	switch (Result)
	{
	case EPropertyBagAlterationResult::SourcePropertyNotFound:
	case EPropertyBagAlterationResult::TargetPropertyNotFound:
		OutError = TEXT("property not found");
		break;
	default:
		OutError = TEXT("internal error");
		break;
	}
	return false;
#else
	Bag->RemovePropertyByName(ParamName);
	(void)OutError;
	return true;
#endif
}

bool TryRenameStateTreeParameter(FInstancedPropertyBag* Bag, FName ParamName, FName NewName, FString& OutError)
{
	if (!Bag)
	{
		OutError = TEXT("parameter bag is null");
		return false;
	}
	if (ParamName.IsNone() || NewName.IsNone())
	{
		OutError = TEXT("name and rename are required");
		return false;
	}
	if (ParamName == NewName)
	{
		return true;
	}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
	const EPropertyBagAlterationResult Result = Bag->RenameProperty(ParamName, NewName);
	if (Result == EPropertyBagAlterationResult::Success)
	{
		return true;
	}

	switch (Result)
	{
	case EPropertyBagAlterationResult::SourcePropertyNotFound:
		OutError = TEXT("source parameter not found");
		break;
	case EPropertyBagAlterationResult::TargetPropertyAlreadyExists:
		OutError = TEXT("target parameter already exists");
		break;
	case EPropertyBagAlterationResult::PropertyNameInvalidCharacters:
		OutError = TEXT("target parameter name contains invalid characters");
		break;
	default:
		OutError = TEXT("internal error");
		break;
	}
	return false;
#else
	OutError = TEXT("rename requires UE 5.6+ (FInstancedPropertyBag::RenameProperty)");
	return false;
#endif
}

void NotifyStateTreeParametersChanged(UStateTree* ST, UStateTreeEditorData* ED, UStateTreeState* State)
{
	if (!ST || !ED)
	{
		return;
	}

	if (State)
	{
		UE::StateTree::Delegates::OnStateParametersChanged.Broadcast(*ST, State->ID);
	}
	else
	{
		UE::StateTree::Delegates::OnParametersChanged.Broadcast(*ST);
	}
}

bool RegisterGameplayTagForStateTree(const FString& TagName, const sol::optional<sol::table>& OptionsOpt, FString& OutResult)
{
	if (TagName.IsEmpty())
	{
		OutResult = TEXT("tag name required");
		return false;
	}

	UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
	FText ErrorText;
	FString FixedString;
	if (!Manager.IsValidGameplayTagString(TagName, &ErrorText, &FixedString))
	{
		OutResult = FString::Printf(TEXT("invalid gameplay tag '%s': %s"), *TagName, *ErrorText.ToString());
		if (!FixedString.IsEmpty())
		{
			OutResult += FString::Printf(TEXT(" (suggested: %s)"), *FixedString);
		}
		return false;
	}

	const FName TagFName(*TagName);
	if (Manager.RequestGameplayTag(TagFName, false).IsValid())
	{
		OutResult = FString::Printf(TEXT("%s already registered"), *TagName);
		return true;
	}

	bool bTransient = false;
	bool bRestricted = false;
	bool bAllowNonRestrictedChildren = true;
	FString Comment;
	FName SourceName = NAME_None;

	if (OptionsOpt.has_value())
	{
		sol::table Options = OptionsOpt.value();
		bTransient = Options.get_or("transient", false);
		bRestricted = Options.get_or("restricted", false);
		bAllowNonRestrictedChildren = Options.get_or("allow_non_restricted_children", true);
		std::string CommentU8 = Options.get_or<std::string>("comment", "");
		if (CommentU8.empty())
		{
			CommentU8 = Options.get_or<std::string>("dev_comment", "");
		}
		Comment = NeoLuaStr::ToFString(CommentU8);

		std::string SourceU8 = Options.get_or<std::string>("source", "");
		if (SourceU8.empty())
		{
			SourceU8 = Options.get_or<std::string>("source_name", "");
		}
		const FString Source = NeoLuaStr::ToFString(SourceU8);
		if (!Source.IsEmpty())
		{
			SourceName = FName(*Source);
		}
	}

	IGameplayTagsEditorModule& TagsEditor = IGameplayTagsEditorModule::Get();
	const bool bAdded = bTransient
		? TagsEditor.AddTransientEditorGameplayTag(TagName)
		: TagsEditor.AddNewGameplayTagToINI(TagName, Comment, SourceName, bRestricted, bAllowNonRestrictedChildren);

	if (!bAdded)
	{
		OutResult = FString::Printf(TEXT("failed to register gameplay tag '%s'"), *TagName);
		return false;
	}

	const FGameplayTag RegisteredTag = Manager.RequestGameplayTag(TagFName, false);
	if (!RegisteredTag.IsValid())
	{
		OutResult = FString::Printf(TEXT("registered '%s' but it is not immediately requestable"), *TagName);
		return false;
	}

	OutResult = FString::Printf(TEXT("%s registered%s"), *TagName, bTransient ? TEXT(" as transient editor tag") : TEXT(""));
	return true;
}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6

// ============================================================================
// Dynamic bindable-source resolver (covers all 12 EStateTreeBindableStructSource
// kinds via VisitGlobalNodes/VisitStateNodes — same enumeration the StateTree
// compiler uses, so anything bindable in the editor UI is reachable from Lua).
// ============================================================================

FString GetBindableTypeTag(EStateTreeBindableStructSource Src)
{
	switch (Src)
	{
		case EStateTreeBindableStructSource::Context:          return TEXT("context");
		case EStateTreeBindableStructSource::Parameter:        return TEXT("parameter");
		case EStateTreeBindableStructSource::Evaluator:        return TEXT("evaluator");
		case EStateTreeBindableStructSource::GlobalTask:       return TEXT("global_task");
		case EStateTreeBindableStructSource::StateParameter:   return TEXT("state_parameter");
		case EStateTreeBindableStructSource::Task:             return TEXT("task");
		case EStateTreeBindableStructSource::Condition:        return TEXT("condition");
		case EStateTreeBindableStructSource::Consideration:    return TEXT("consideration");
		case EStateTreeBindableStructSource::TransitionEvent:  return TEXT("transition_event");
		case EStateTreeBindableStructSource::StateEvent:       return TEXT("state_event");
		case EStateTreeBindableStructSource::PropertyFunction: return TEXT("property_function");
		case EStateTreeBindableStructSource::Transition:       return TEXT("transition");
	}
	return TEXT("unknown");
}

struct FResolvedBindable
{
	FGuid ID;
	const UStruct* Struct = nullptr;
	EStateTreeBindableStructSource DataSource = EStateTreeBindableStructSource::Task;
	FString TypeTag;
	FString StateName;        // empty for global-scope sources
	FString Name;             // FStateTreeBindableStructDesc::Name as string
	int32 IndexInScope = -1;  // 0-based index within the (state, type) bucket
	FString Selector;         // canonical "<type>:<state>:<name>"
};

// Walks every bindable source/target the StateTree exposes (global + per-state)
// and emits one callback per node. Tracks per-(state, type) ordering so callers
// can match by index OR by name.
void EnumerateBindables(UStateTreeEditorData* ED, TFunctionRef<void(const FResolvedBindable&)> OnFound)
{
	if (!ED) return;

	auto Emit = [&OnFound](const UStateTreeState* State,
	                       const FStateTreeBindableStructDesc& Desc,
	                       TMap<TPair<FString, FString>, int32>& IndexByScope)
	{
		FResolvedBindable R;
		R.ID         = Desc.ID;
		R.Struct     = Desc.Struct;
		R.DataSource = Desc.DataSource;
		R.TypeTag    = GetBindableTypeTag(Desc.DataSource);
		R.StateName  = State ? State->Name.ToString() : FString();
		R.Name       = Desc.Name.ToString();

		const TPair<FString, FString> Scope(R.StateName, R.TypeTag);
		int32& Counter = IndexByScope.FindOrAdd(Scope);
		R.IndexInScope = Counter++;

		R.Selector = FString::Printf(TEXT("%s:%s:%s"), *R.TypeTag, *R.StateName, *R.Name);
		OnFound(R);
	};

	TMap<TPair<FString, FString>, int32> GlobalIndex;
	ED->VisitGlobalNodes(
		[&Emit, &GlobalIndex](const UStateTreeState* State,
		                      const FStateTreeBindableStructDesc& Desc,
		                      const FStateTreeDataView /*Value*/) -> EStateTreeVisitor
		{
			Emit(State, Desc, GlobalIndex);
			return EStateTreeVisitor::Continue;
		});

	ED->VisitHierarchy(
		[ED, &Emit](UStateTreeState& State, UStateTreeState* /*Parent*/) -> EStateTreeVisitor
		{
			TMap<TPair<FString, FString>, int32> StateIndex;
			ED->VisitStateNodes(State,
				[&Emit, &StateIndex](const UStateTreeState* InState,
				                     const FStateTreeBindableStructDesc& Desc,
				                     const FStateTreeDataView /*Value*/) -> EStateTreeVisitor
				{
					Emit(InState, Desc, StateIndex);
					return EStateTreeVisitor::Continue;
				});
			return EStateTreeVisitor::Continue;
		});
}

// Resolve "<type>:<state>:<key>" — key may be a Desc.Name OR a 0-based per-scope index.
// For globals use empty <state> (e.g. "parameter::Parameters", "context::Self").
// If <key> is empty AND there is exactly one bindable in the (type, state) scope,
// that single entry is returned (ergonomic shortcut for "the global parameter bag").
bool ResolveBindableSelector(UStateTreeEditorData* ED, const FString& Selector,
                             FResolvedBindable& Out, FString& OutError)
{
	TArray<FString> Parts;
	Selector.ParseIntoArray(Parts, TEXT(":"), /*bCullEmpty=*/false);
	if (Parts.Num() != 3)
	{
		OutError = FString::Printf(
			TEXT("invalid selector '%s' — expected '<type>:<state>:<key>' (state empty for global, key may be index or name)"),
			*Selector);
		return false;
	}

	const FString& WantType  = Parts[0];
	const FString& WantState = Parts[1];
	const FString& WantKey   = Parts[2];

	int32 WantIndex = INDEX_NONE;
	const bool bKeyIsNumeric = !WantKey.IsEmpty() && WantKey.IsNumeric();
	if (bKeyIsNumeric) LexFromString(WantIndex, *WantKey);

	bool bFoundName = false;  FResolvedBindable NameMatch;
	bool bFoundIndex = false; FResolvedBindable IndexMatch;
	int32 ScopeCount = 0;     FResolvedBindable ScopeOnly;

	EnumerateBindables(ED, [&](const FResolvedBindable& R)
	{
		if (!R.TypeTag.Equals(WantType, ESearchCase::IgnoreCase)) return;
		if (!R.StateName.Equals(WantState, ESearchCase::IgnoreCase)) return;

		++ScopeCount;
		if (ScopeCount == 1) ScopeOnly = R;

		if (!bFoundName && R.Name.Equals(WantKey, ESearchCase::IgnoreCase))
		{
			NameMatch = R;
			bFoundName = true;
		}
		if (!bFoundIndex && bKeyIsNumeric && R.IndexInScope == WantIndex)
		{
			IndexMatch = R;
			bFoundIndex = true;
		}
	});

	if (bFoundName)  { Out = NameMatch;  return true; }
	if (bFoundIndex) { Out = IndexMatch; return true; }
	if (WantKey.IsEmpty() && ScopeCount == 1) { Out = ScopeOnly; return true; }

	OutError = (ScopeCount == 0)
		? FString::Printf(TEXT("no bindables found for type='%s' state='%s'. Try list(\"binding_sources\")."), *WantType, *WantState)
		: FString::Printf(TEXT("no bindable matches selector '%s' (%d candidates in scope). Try list(\"binding_sources\")."), *Selector, ScopeCount);
	return false;
}

// Validate a property path against its struct type. Empty path is allowed (binds the
// whole struct). Catches typos at add() time so the user gets an immediate error
// rather than a "Malformed property path" diagnostic at compile time.
bool ValidateBindingPropertyPath(const UStruct* Struct, const FPropertyBindingPath& Path, FString& OutError)
{
	if (!Struct)
	{
		OutError = TEXT("source/target struct type is unknown");
		return false;
	}
	if (Path.NumSegments() == 0)
	{
		return true;
	}
	TArray<FPropertyBindingPathIndirection> Indirections;
	if (!Path.ResolveIndirections(Struct, Indirections))
	{
		OutError = FString::Printf(TEXT("property path '%s' does not resolve on %s"),
			*Path.ToString(), *GetNameSafe(Struct));
		return false;
	}
	return true;
}

#endif // ENGINE_MINOR_VERSION >= 6

struct FStateTreeSchemaPropertyRequest
{
	FString Name;
	NeoLuaProperty::FPropertyValueInput Value;
};

struct FPreparedStateTreeSchemaProperty
{
	FProperty* Property = nullptr;
	void* OldValue = nullptr;
	void* NewValue = nullptr;
};

void NotifyStateTreeSchemaPropertyChanged(UStateTreeSchema* Schema, FProperty* Property)
{
	if (!Schema || !Property)
	{
		return;
	}

	FEditPropertyChain PropertyChain;
	PropertyChain.AddTail(Property);
	PropertyChain.SetActiveMemberPropertyNode(Property);
	PropertyChain.SetActivePropertyNode(Property);
	FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet);
	ChangeEvent.SetActiveMemberProperty(Property);
	FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangeEvent);
	Schema->PostEditChangeChainProperty(ChainEvent);
}

bool ApplyStateTreeSchemaProperties(
	UStateTree* StateTree,
	UStateTreeSchema* Schema,
	const TArray<FStateTreeSchemaPropertyRequest>& Requests,
	FString& OutError)
{
	if (!Schema)
	{
		OutError = TEXT("StateTree has no schema instance");
		return false;
	}
	if (Requests.IsEmpty())
	{
		OutError = TEXT("properties must contain at least one entry");
		return false;
	}

	TArray<FPreparedStateTreeSchemaProperty> Prepared;
	Prepared.Reserve(Requests.Num());
	auto CleanupPrepared = [&Prepared]()
	{
		for (FPreparedStateTreeSchemaProperty& Entry : Prepared)
		{
			if (!Entry.Property)
			{
				continue;
			}
			if (Entry.OldValue)
			{
				Entry.Property->DestroyAndFreeValue(Entry.OldValue);
				Entry.OldValue = nullptr;
			}
			if (Entry.NewValue)
			{
				Entry.Property->DestroyAndFreeValue(Entry.NewValue);
				Entry.NewValue = nullptr;
			}
		}
	};

	// Validate and materialize the complete batch before the first live write.
	// A malformed later entry must not partially apply an earlier one.
	for (const FStateTreeSchemaPropertyRequest& Request : Requests)
	{
		FProperty* Property = NeoLuaProperty::FindPropertyByName(Schema->GetClass(), Request.Name);
		if (!Property)
		{
			OutError = FString::Printf(TEXT("schema property '%s' was not found on %s"),
				*Request.Name, *Schema->GetClass()->GetName());
			CleanupPrepared();
			return false;
		}
		if (!Property->HasAnyPropertyFlags(CPF_Edit)
			|| Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient | CPF_EditConst))
		{
			OutError = FString::Printf(TEXT("schema property '%s' is not editable"), *Property->GetName());
			CleanupPrepared();
			return false;
		}

		FPreparedStateTreeSchemaProperty& Entry = Prepared.AddDefaulted_GetRef();
		Entry.Property = Property;
		Entry.OldValue = Property->AllocateAndInitializeValue();
		Entry.NewValue = Property->AllocateAndInitializeValue();
		void* CurrentValue = Property->ContainerPtrToValuePtr<void>(Schema);
		Property->CopyCompleteValue(Entry.OldValue, CurrentValue);
		Property->CopyCompleteValue(Entry.NewValue, CurrentValue);
		FString SetError;
		if (!NeoLuaProperty::SetPropertyValue(
			Property, Entry.NewValue, nullptr, Request.Value, SetError))
		{
			OutError = FString::Printf(TEXT("schema property '%s': %s"),
				*Property->GetName(), *SetError);
			CleanupPrepared();
			return false;
		}

		// ImportText accepts some unresolved hard-object paths by materializing a
		// null pointer. That is not a successful mutation: reject it during the
		// preflight phase so the complete batch remains untouched.
		if (FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			const FString RequestedObject = Request.Value.bIsString
				? Request.Value.StringValue.TrimStartAndEnd()
				: FString();
			const bool bRequestedClear = RequestedObject.IsEmpty()
				|| RequestedObject.Equals(TEXT("None"), ESearchCase::IgnoreCase);
			UObject* MaterializedObject = ObjectProperty->GetObjectPropertyValue(Entry.NewValue);
			if (bRequestedClear && Property->HasMetaData(TEXT("NoClear")))
			{
				OutError = FString::Printf(TEXT("schema property '%s' cannot be cleared"),
					*Property->GetName());
				CleanupPrepared();
				return false;
			}
			if (!bRequestedClear && Request.Value.bIsString && !MaterializedObject)
			{
				OutError = FString::Printf(
					TEXT("schema property '%s' could not resolve object '%s'"),
					*Property->GetName(), *RequestedObject);
				CleanupPrepared();
				return false;
			}
		}
	}

	UPackage* Package = Schema->GetOutermost();
	const bool bWasDirty = Package && Package->IsDirty();
	// Own-transaction rule: configure("schema") runs nested inside the Lua
	// segment transaction. A bare Transaction.Cancel() there would discard the
	// caller's whole record (UTransBuffer::Cancel, EditorTransaction.cpp:1411),
	// so the refusal below compensates explicitly and only cancels a record this
	// call opened itself (CancelIfOwned).
	FNeoOwnedScopedTransaction Transaction(
		NSLOCTEXT("AIK", "ConfigureStateTreeSchema", "Configure StateTree Schema"));
	Schema->Modify();

	int32 AppliedCount = 0;
	for (FPreparedStateTreeSchemaProperty& Entry : Prepared)
	{
		void* CurrentValue = Entry.Property->ContainerPtrToValuePtr<void>(Schema);
		Schema->PreEditChange(Entry.Property);
		Entry.Property->CopyCompleteValue(CurrentValue, Entry.NewValue);
		NotifyStateTreeSchemaPropertyChanged(Schema, Entry.Property);
		AppliedCount++;

#if WITH_DEV_AUTOMATION_TESTS
		if (GStateTreeSchemaApplyFailureStage == 1)
		{
			OutError = FString::Printf(
				TEXT("Injected schema apply failure after writing '%s'"),
				*Entry.Property->GetName());
			break;
		}
#endif
		if (!Entry.Property->Identical(CurrentValue, Entry.NewValue, PPF_None))
		{
			OutError = FString::Printf(
				TEXT("schema property '%s' did not preserve the requested value"),
				*Entry.Property->GetName());
			break;
		}
	}

	if (!OutError.IsEmpty())
	{
		// UE 5.8 transaction cancellation discards the record without replaying
		// it, so compensate the live object explicitly before cancelling.
		for (int32 Index = AppliedCount - 1; Index >= 0; --Index)
		{
			FPreparedStateTreeSchemaProperty& Entry = Prepared[Index];
			void* CurrentValue = Entry.Property->ContainerPtrToValuePtr<void>(Schema);
			Schema->PreEditChange(Entry.Property);
			Entry.Property->CopyCompleteValue(CurrentValue, Entry.OldValue);
			NotifyStateTreeSchemaPropertyChanged(Schema, Entry.Property);
		}
		Transaction.CancelIfOwned();
		if (Package)
		{
			Package->SetDirtyFlag(bWasDirty);
		}
		CleanupPrepared();
		return false;
	}

	// Validation can repair editor data and remove bindings that the new schema
	// no longer permits. Keep those engine-authored changes in this transaction
	// so one editor Undo restores the entire StateTree mutation.
	if (StateTree)
	{
		StateTreeFinalize(StateTree);
	}
	else
	{
		Schema->MarkPackageDirty();
	}
	CleanupPrepared();
	return true;
}

} // namespace

// ============================================================================
// Lua Binding
// ============================================================================

static TArray<FLuaFunctionDoc> StateTreeDocs = {
	{ TEXT("open_asset(\"/Game/..\"):add(type, params)"),
	  TEXT("Add state/task/evaluator/global_task/transition/condition/transition_condition/consideration/property_function/binding/parameter. Call help() for parameter shapes.") },
	{ TEXT("open_asset(\"/Game/..\"):remove(type, id)"),
	  TEXT("Remove a state (by name), evaluator/global_task (by index), task/transition/condition/consideration (by {state,index}), transition_condition/binding/parameter (by descriptor table).") },
	{ TEXT("open_asset(\"/Game/..\"):list(type, opts?)"),
	  TEXT("Enumerate states/evaluators/global_tasks/parameters/bindings, task_types/condition_types/evaluator_types/consideration_types/schemas, per-state tasks/transitions/enter_conditions/considerations, or node property lists such as task_properties.") },
	{ TEXT("open_asset(\"/Game/..\"):configure(type, params)"),
	  TEXT("Configure schema/state/linked_parameter/transition/task/condition/consideration/global_tasks_completion. Schema properties use {properties={Property=value}}; other types support required_event tables, linked parameter overrides, delegate_binding for OnDelegate, NextSelectableState targets, and Multiply + ExpressionIndent on expressions.") },
	{ TEXT("open_asset(\"/Game/..\"):set_properties({state=..,node_type=..,index=..,properties={..}})"),
	  TEXT("Set UPROPERTYs on a task/condition/consideration/evaluator/global_task by reflection, including ExpressionOperand (And|Or|Copy|Multiply) and ExpressionIndent.") },
	{ TEXT("open_asset(\"/Game/..\"):set_schema(class_name)"),
	  TEXT("Assign a UStateTreeSchema subclass (e.g. 'StateTreeComponentSchema'). Schema class discovery via list(\"schemas\").") },
	{ TEXT("open_asset(\"/Game/..\"):move_state({name=..,parent=..,index=..})"),
	  TEXT("Reparent/reorder a state. Empty parent moves to root. Index selects insertion position in the new parent's children (or subtrees).") },
	{ TEXT("open_asset(\"/Game/..\"):compile()"),
	  TEXT("Run the StateTree compiler. Returns {success, message}; message includes actionable compiler diagnostics (e.g. missing OnDelegate binding, invalid OnEvent setup).") },
	{ TEXT("open_asset(\"/Game/..\"):info()"),
	  TEXT("Summary counts: states/tasks/transitions/evaluators/global_tasks/subtrees plus schema class and global_tasks_completion.") },
};

static void BindStateTree(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("register_gameplay_tag", [&Session](const std::string& TagName, sol::optional<sol::table> Options, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const FString FTagName = NeoLuaStr::ToFString(TagName);
		FString ResultText;
		if (!RegisterGameplayTagForStateTree(FTagName, Options, ResultText))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] register_gameplay_tag(\"%s\") -> %s"), *FTagName, *ResultText));
			return sol::make_object(LuaView, false);
		}

		Session.Log(FString::Printf(TEXT("[OK] register_gameplay_tag(\"%s\") -> %s"), *FTagName, *ResultText));
		return sol::make_object(LuaView, true);
	});

	Lua.set_function("_enrich_state_tree", [&Session](sol::table AssetObj, sol::this_state S)
	{
		sol::state_view LuaView(S);
		std::string PathStr = AssetObj.get<std::string>("path");
		FString FPath = NeoLuaStr::ToFString(PathStr);
		UStateTree* ST = NeoLuaAsset::Resolve<UStateTree>(FPath);
		if (!ST) return;

		UStateTreeEditorData* ED = Cast<UStateTreeEditorData>(ST->EditorData.Get());
		if (!ED) return;

		// Capture weak + path so stale handles can re-resolve after engine re-instantiation
		// (UStateTreeEditingSubsystem::ValidateStateTree may duplicate/replace EditorData —
		//  StateTreeEditingSubsystem.cpp:177). Lambdas below call ResolveST() before use.
		TWeakObjectPtr<UStateTree> WeakST(ST);
		FString CapturedPath = FPath;
		auto ResolveST = [WeakST, CapturedPath, &Session](UStateTree*& OutST, UStateTreeEditorData*& OutED) -> bool
		{
			OutST = WeakST.IsValid() ? WeakST.Get() : nullptr;
			if (!OutST)
			{
				OutST = NeoLuaAsset::Resolve<UStateTree>(CapturedPath);
			}
			if (!OutST)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] StateTree '%s' is no longer loaded"), *CapturedPath));
				return false;
			}
			OutED = Cast<UStateTreeEditorData>(OutST->EditorData.Get());
			if (!OutED)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] StateTree '%s' has no editor data"), *CapturedPath));
				return false;
			}
			return true;
		};

		AssetObj["_help_text"] =
			"Element types for add/remove/list:\n"
			"  state              — hierarchical state (State/Group/Linked/Subtree)\n"
			"  task               — task on a state (e.g. StateTreeDelayTask)\n"
			"  evaluator          — global evaluator\n"
			"  global_task        — global task (runs every tick)\n"
			"  transition         — state transition (trigger + target)\n"
			"  condition          — enter condition on a state\n"
			"  transition_condition — condition on a transition\n"
			"  consideration      — utility AI consideration\n"
			"  binding            — property binding between nodes\n"
			"  parameter          — state or global parameter\n"
			"\n"
			"add(type, params):\n"
			"  add(\"state\", {name=\"Idle\", parent=\"Root\", type=\"State\",\n"
			"    description=\"..\", selection_behavior=\"TrySelectChildrenInOrder\",\n"
			"    tasks_completion=\"Any\", tag=\"AI.State\", weight=1.0, custom_tick_rate=0.5,\n"
			"    required_event=\"Tag.Name\" | {tag=\"..\", payload_struct=\"/Script/Path.Name\", consume_on_select=true}})\n"
			"  add(\"task\", {state=\"Idle\", type=\"StateTreeDelayTask\"})\n"
			"    schemas with AllowMultipleTasks=false expose the task as index 0 only\n"
			"  add(\"evaluator\", {type=\"MyEvaluator\"})\n"
			"  add(\"global_task\", {type=\"MyGlobalTask\"})\n"
			"  add(\"transition\", {state=\"Idle\", trigger=\"OnStateCompleted\", target=\"Patrol\",\n"
			"    priority=\"Normal\", event_tag=\"Tag.Name\" | {tag=..,payload_struct=..,consume_on_select=..}, delay=2.0,\n"
			"    delegate_binding={source_state=\"..\", source_node_type=\"task\", source_index=0, source_property=\"MyDelegate\"}})\n"
			"    triggers: OnStateCompleted, OnStateSucceeded, OnStateFailed, OnTick, OnEvent, OnDelegate\n"
			"    target types: <StateName>, Succeeded, Failed, NextState, NextSelectableState, None\n"
			"  add(\"condition\", {state=\"Idle\", type=\"StateTreeCompareBoolCondition\"})\n"
			"  add(\"transition_condition\", {state=\"Idle\", transition_index=0, type=\"...\"})\n"
			"  add(\"consideration\", {state=\"Idle\", type=\"MyConsideration\"})\n"
			"  add(\"property_function\", {type=\"FStateTreeMultiplyFloatPropertyFunction\",\n"
			"        target=\"task:Walk:0\", target_property=\"Speed\", output_property=\"Result\"})\n"
			"  add(\"binding\", {source=\"<type>:<state>:<key>\", source_property=\"..\",\n"
			"                    target=\"<type>:<state>:<key>\", target_property=\"..\"})\n"
			"    selector format: <type>:<state>:<key> (state empty for global; key = name OR per-scope index)\n"
			"    types: parameter, state_parameter, context, evaluator, global_task,\n"
			"           task, condition, consideration, transition_event, state_event,\n"
			"           property_function, transition\n"
			"    example: source=\"parameter::Parameters\", source_property=\"Speed\",\n"
			"             target=\"task:Walk:0\",        target_property=\"Speed\"\n"
			"    discover valid selectors with list(\"binding_sources\")\n"
			"  legacy form (editor-node sources only): {source_state, source_node_type, source_index,\n"
			"    source_property, target_state, target_node_type, target_index, target_property}\n"
			"  add(\"parameter\", {state=\"\" (empty=global), name=\"Health\",\n"
			"       type=\"Float\" | {type=\"Enum|Struct|Object|SoftObject|Class|SoftClass\", enum=..|struct=..|class=..,\n"
			"                          container=\"Array\"|\"Set\"},\n"
			"       value=<lua value>})\n"
			"\n"
			"remove(type, id):\n"
			"  remove(\"state\", \"Idle\")\n"
			"  remove(\"task\", {state=\"Idle\", index=0})\n"
			"  remove(\"evaluator\", 0)  — by global index\n"
			"  remove(\"global_task\", 0)\n"
			"  remove(\"transition\", {state=\"Idle\", index=0})\n"
			"  remove(\"condition\", {state=\"Idle\", index=0})\n"
			"  remove(\"transition_condition\", {state=\"Idle\", transition_index=0, condition_index=0})\n"
			"  remove(\"consideration\", {state=\"Idle\", index=0})\n"
			"  remove(\"binding\", {target=\"<type>:<state>:<key>\", property=\"..\"})\n"
			"  remove(\"binding\", {state=\"Idle\", node_type=\"task\", index=0, property=\"Delay\"})  -- legacy\n"
			"  remove(\"parameter\", {state=\"\" (empty=global), name=\"Health\"})\n"
			"\n"
			"list(type, opts?):\n"
			"  list(\"states\"), list(\"evaluators\"), list(\"global_tasks\")\n"
			"  list(\"parameters\")                    — global parameters\n"
			"  list(\"parameters\", {state=\"Idle\"})    — state parameters\n"
			"  list(\"bindings\")                       — existing property bindings\n"
			"  list(\"binding_sources\")                — every bindable source/target with canonical selector\n"
			"  list(\"task_types\"), list(\"condition_types\"), list(\"evaluator_types\")\n"
			"  list(\"property_function_types\")\n"
			"  list(\"consideration_types\"), list(\"schemas\")\n"
			"  list(\"tasks\", {state=\"Idle\"})       — per-state task listing\n"
			"  list(\"transitions\", {state=\"Idle\"})  — per-state transition listing\n"
			"  list(\"enter_conditions\", {state=\"Idle\"}) — per-state enter conditions\n"
			"  list(\"considerations\", {state=\"Idle\"})   — per-state considerations\n"
			"  list(\"task_properties\", {state=\"Idle\", index=0}) — reflected node/instance properties\n"
			"  list(\"condition_properties\", {state=\"Idle\", index=0})\n"
			"  list(\"transition_condition_properties\", {state=\"Idle\", transition_index=0, condition_index=0})\n"
			"  list(\"evaluator_properties\", {index=0}), list(\"global_task_properties\", {index=0})\n"
			"\n"
			"configure(type, params):\n"
			"  configure(\"schema\", {properties={ContextActorClass=\"/Game/AI/BP_Guard.BP_Guard_C\"}})\n"
			"  configure(\"state\", {name=\"Idle\", enabled=true, description=\"..\",\n"
			"    selection_behavior=\"TrySelectChildrenInOrder\", tasks_completion=\"Any\",\n"
			"    tag=\"AI.State.Idle\", weight=1.0, custom_tick_rate=0.5,\n"
			"    linked_asset=\"/Game/Path/ToTree\", linked_subtree=\"SubtreeName\",\n"
			"    rename=\"NewName\", required_event=\"Tag.Name\" (or \"none\" to clear),\n"
			"    check_prerequisites_for_child=true})\n"
			"  configure(\"transition\", {state=\"Idle\", index=0, transition_enabled=true,\n"
			"    delay=2.0, delay_random_variance=0.5, priority=\"High\",\n"
			"    trigger=\"OnStateCompleted\", target=\"StateName\", event_tag=\"Tag.Name\"})\n"
			"  configure(\"task\", {state=\"Idle\", index=0, Duration=5.0})  — set task properties\n"
			"  configure(\"condition\", {state=\"Combat\", index=0, Invert=true})  — set condition properties\n"
			"  configure(\"global_tasks_completion\", {value=\"Any\"})  — Any or All\n"
			"\n"
			"Action methods:\n"
			"  compile()         — compile StateTree, returns {success, message}\n"
			"  info()            — summary of states, tasks, transitions\n"
			"  set_properties({state=\"..\", node_type=\"task\", index=0, properties={Duration=5.0}})\n"
			"  set_schema(\"StateTreeComponentSchema\")\n"
			"  move_state({name=\"Idle\", parent=\"Root\", index=0})  — reparent/reorder state\n";

		AssetObj.set_function("register_gameplay_tag", [&Session](sol::table /*self*/,
			const std::string& TagName, sol::optional<sol::table> Options, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			const FString FTagName = NeoLuaStr::ToFString(TagName);
			FString ResultText;
			if (!RegisterGameplayTagForStateTree(FTagName, Options, ResultText))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] register_gameplay_tag(\"%s\") -> %s"), *FTagName, *ResultText));
				return sol::make_object(Lua, false);
			}

			Session.Log(FString::Printf(TEXT("[OK] register_gameplay_tag(\"%s\") -> %s"), *FTagName, *ResultText));
			return sol::make_object(Lua, true);
		});

		// ---- add(type, params) ----
		AssetObj.set_function("add", [ResolveST, &Session](sol::table /*self*/,
			const std::string& Type, sol::optional<sol::table> Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			FString FType = NeoLuaStr::ToFString(Type);

			if (FType.Equals(TEXT("state"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"state\") -> {name=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string Name = P.get_or<std::string>("name", "");
				if (Name.empty()) { Session.Log(TEXT("[FAIL] add(\"state\") -> name required")); return sol::lua_nil; }

				FString FName = NeoLuaStr::ToFString(Name);
				if (FindStateInEditor(ED, FName)) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"state\") -> '%s' already exists"), *FName)); return sol::lua_nil; }

				std::string ParentStr = P.get_or<std::string>("parent", "");
				std::string TypeStr = P.get_or<std::string>("type", "State");
				std::string SelStr = P.get_or<std::string>("selection_behavior", "TrySelectChildrenInOrder");
				bool bEnabled = P.get_or("enabled", true);
				std::string LinkedAssetStr = P.get_or<std::string>("linked_asset", "");
				UStateTree* RequestedLinkedAsset = nullptr;
				if (!LinkedAssetStr.empty())
				{
					RequestedLinkedAsset = NeoLuaAsset::Resolve<UStateTree>(NeoLuaStr::ToFString(LinkedAssetStr));
				}
				EStateTreeStateType RequestedStateType = ParseStateType(NeoLuaStr::ToFString(TypeStr));
				if (RequestedLinkedAsset)
				{
					RequestedStateType = EStateTreeStateType::LinkedAsset;
				}
				EStateTreeStateSelectionBehavior RequestedSelectionBehavior = ParseSelBehavior(NeoLuaStr::ToFString(SelStr));
				FString SchemaError;
				if (!SchemaAllowsStateType(ED, RequestedStateType, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"state\") -> %s"), *SchemaError));
					return sol::lua_nil;
				}
				if (StateTypeUsesPredefinedSelection(RequestedStateType))
				{
					RequestedSelectionBehavior = EStateTreeStateSelectionBehavior::TryEnterState;
				}
				else if (!SchemaAllowsStateSelection(ED, RequestedSelectionBehavior, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"state\") -> %s"), *SchemaError));
					return sol::lua_nil;
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				std::string TasksCompStr = P.get_or<std::string>("tasks_completion", "");
				EStateTreeTaskCompletionType RequestedTasksCompletion = ParseTasksCompletion(NeoLuaStr::ToFString(TasksCompStr));
				if (!TasksCompStr.empty() && !SchemaAllowsTasksCompletion(ED, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"state\") -> %s"), *SchemaError));
					return sol::lua_nil;
				}
#endif

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTState", "Add StateTree State"));
				ED->Modify();

				FString FParent = NeoLuaStr::ToFString(ParentStr);
				UObject* Outer = static_cast<UObject*>(ED);
				UStateTreeState* ParentState = nullptr;
				if (!FParent.IsEmpty())
				{
					ParentState = FindStateInEditor(ED, FParent);
					if (!ParentState) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"state\") -> parent '%s' not found"), *FParent)); return sol::lua_nil; }
					Outer = ParentState;
				}

				UStateTreeState* NewState = NewObject<UStateTreeState>(Outer, ::NAME_None, RF_Transactional);
				NewState->Name = ::FName(*FName);
				NewState->Type = RequestedStateType;
				NewState->SelectionBehavior = RequestedSelectionBehavior;
				NewState->bEnabled = bEnabled;
				NewState->ID = FGuid::NewGuid();

				std::string TagStr = P.get_or<std::string>("tag", "");
				if (!TagStr.empty())
					NewState->Tag = FGameplayTag::RequestGameplayTag(::FName(UTF8_TO_TCHAR(TagStr.c_str())), false);

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				std::string DescStr = P.get_or<std::string>("description", "");
				if (!DescStr.empty())
					NewState->Description = NeoLuaStr::ToFString(DescStr);

				if (!TasksCompStr.empty())
					NewState->TasksCompletion = RequestedTasksCompletion;
#endif

				double WeightVal = P.get_or("weight", 0.0);
				if (WeightVal > 0.0)
					NewState->Weight = static_cast<float>(WeightVal);

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				double CustomTickVal = P.get_or("custom_tick_rate", 0.0);
				if (CustomTickVal > 0.0)
				{
					NewState->bHasCustomTickRate = true;
					NewState->CustomTickRate = static_cast<float>(CustomTickVal);
				}
#endif

				if (!LinkedAssetStr.empty())
				{
					FString FLinkedAsset = NeoLuaStr::ToFString(LinkedAssetStr);
					if (RequestedLinkedAsset)
					{
						NewState->Type = EStateTreeStateType::LinkedAsset;
						NewState->SetLinkedStateAsset(RequestedLinkedAsset);
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] add(\"state\") -> linked_asset '%s' not found, skipping"), *FLinkedAsset));
					}
				}

				// Optional required_event (string tag or table {tag, payload_struct, consume_on_select})
				sol::object ReqEventObj = P.get<sol::object>("required_event");
				if (ReqEventObj.valid() && ReqEventObj != sol::lua_nil)
				{
					FString DescErr;
					if (ApplyEventDescFromLua(NewState->RequiredEventToEnter, ReqEventObj, DescErr))
					{
						NewState->bHasRequiredEventToEnter = NewState->RequiredEventToEnter.IsValid();
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[WARN] add(\"state\") -> required_event: %s"), *DescErr));
					}
				}

				if (ParentState)
				{
					ParentState->Modify();
					NewState->Parent = ParentState;
					ParentState->Children.Add(NewState);
				}
				else
				{
					ED->SubTrees.Add(NewState);
				}

				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] add(\"state\", name=\"%s\", parent=\"%s\")"), *FName, *FParent));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"task\") -> {state=.., type=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string StateName = P.get_or<std::string>("state", "");
				std::string NodeType = P.get_or<std::string>("type", "");
				if (StateName.empty() || NodeType.empty()) { Session.Log(TEXT("[FAIL] add(\"task\") -> state and type required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"task\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeTaskBase::StaticStruct(), UStateTreeTaskBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"task\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				FStateTreeEditorNode* Node = nullptr;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				const bool bUseSingleTask = StateTreeUsesSingleTask(ED);
				if (bUseSingleTask && State->SingleTask.Node.IsValid())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"task\") -> schema '%s' allows only a single task at index 0 for state '%s'"), *ED->Schema->GetClass()->GetName(), *FState));
					return sol::lua_nil;
				}
#endif

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTTask", "Add StateTree Task"));
				ED->Modify();
				State->Modify();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				if (bUseSingleTask)
				{
					State->Tasks.Reset();
					Node = &State->SingleTask;
				}
				else
				{
					Node = &State->Tasks.AddDefaulted_GetRef();
				}
#else
				Node = &State->Tasks.AddDefaulted_GetRef();
#endif
				InitEditorNode(*Node, ResolvedType, State);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"task\", state=\"%s\", type=\"%s\")"), *FState, *ResolvedType.GetLogName()));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("evaluator"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"evaluator\") -> {type=..} required")); return sol::lua_nil; }
				std::string NodeType = Params.value().get_or<std::string>("type", "");
				if (NodeType.empty()) { Session.Log(TEXT("[FAIL] add(\"evaluator\") -> type required")); return sol::lua_nil; }

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeEvaluatorBase::StaticStruct(), UStateTreeEvaluatorBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"evaluator\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTEval", "Add StateTree Evaluator"));
				ED->Modify();
				FStateTreeEditorNode& Node = ED->Evaluators.AddDefaulted_GetRef();
				InitEditorNode(Node, ResolvedType, ED);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"evaluator\", type=\"%s\", index=%d)"), *ResolvedType.GetLogName(), ED->Evaluators.Num() - 1));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("global_task"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"global_task\") -> {type=..} required")); return sol::lua_nil; }
				std::string NodeType = Params.value().get_or<std::string>("type", "");
				if (NodeType.empty()) { Session.Log(TEXT("[FAIL] add(\"global_task\") -> type required")); return sol::lua_nil; }

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeTaskBase::StaticStruct(), UStateTreeTaskBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"global_task\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTGTask", "Add StateTree Global Task"));
				ED->Modify();
				FStateTreeEditorNode& Node = ED->GlobalTasks.AddDefaulted_GetRef();
				InitEditorNode(Node, ResolvedType, ED);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"global_task\", type=\"%s\", index=%d)"), *ResolvedType.GetLogName(), ED->GlobalTasks.Num() - 1));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("transition"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"transition\") -> {state=.., trigger=.., target=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string StateName = P.get_or<std::string>("state", "");
				if (StateName.empty()) { Session.Log(TEXT("[FAIL] add(\"transition\") -> state required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				std::string TriggerStr = P.get_or<std::string>("trigger", "OnStateCompleted");
				std::string TargetStr = P.get_or<std::string>("target", "");
				std::string PriorityStr = P.get_or<std::string>("priority", "Normal");
				std::string TypeStr = P.get_or<std::string>("type", "");

				EStateTreeTransitionTrigger Trigger = ParseTrigger(NeoLuaStr::ToFString(TriggerStr));
				// Determine transition type: explicit "type" param, or infer from target
				// (if target is a state name → GotoState, if empty and no type → GotoState default)
				EStateTreeTransitionType TransType = !TypeStr.empty()
					? ParseTransType(NeoLuaStr::ToFString(TypeStr))
					: (!TargetStr.empty() ? ParseTransType(NeoLuaStr::ToFString(TargetStr)) : EStateTreeTransitionType::GotoState);
				EStateTreeTransitionPriority Priority = ParsePriority(NeoLuaStr::ToFString(PriorityStr));

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTTrans", "Add StateTree Transition"));
				ED->Modify();
				State->Modify();
				const int32 AddedTransitionIndex = State->Transitions.Num();
				FStateTreeTransition& Trans = State->Transitions.AddDefaulted_GetRef();
				auto RollbackTransition = [&]()
				{
					if (State->Transitions.IsValidIndex(AddedTransitionIndex))
					{
						State->Transitions.RemoveAt(AddedTransitionIndex);
					}
				};
				Trans.ID = FGuid::NewGuid();
				Trans.Trigger = Trigger;
				Trans.Priority = Priority;
				Trans.State.LinkType = TransType;

				if (TransType == EStateTreeTransitionType::GotoState && !TargetStr.empty())
				{
					FString FTarget = NeoLuaStr::ToFString(TargetStr);
					UStateTreeState* Target = FindStateInEditor(ED, FTarget);
					if (Target)
					{
						Trans.State.ID = Target->ID;
						Trans.State.Name = Target->Name;
					}
					else
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> target '%s' not found"), *FTarget));
						RollbackTransition();
						return sol::lua_nil;
					}
				}

				// Event payload — string (tag-only) or table {tag=.., payload_struct=.., consume_on_select=..}
				sol::object EventObj = P.get<sol::object>("event_tag");
				if (!EventObj.valid() || EventObj == sol::lua_nil)
				{
					EventObj = P.get<sol::object>("required_event");
				}
				if (Trigger == EStateTreeTransitionTrigger::OnEvent)
				{
					if (!EventObj.valid() || EventObj == sol::lua_nil)
					{
						Session.Log(TEXT("[FAIL] add(\"transition\") -> OnEvent trigger requires event_tag (string or {tag=..., payload_struct=..., consume_on_select=...})"));
						RollbackTransition();
						return sol::lua_nil;
					}
					FString DescErr;
					if (!ApplyEventDescFromLua(Trans.RequiredEvent, EventObj, DescErr))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> invalid event payload: %s"), *DescErr));
						RollbackTransition();
						return sol::lua_nil;
					}
					if (!Trans.RequiredEvent.IsValid())
					{
						Session.Log(TEXT("[FAIL] add(\"transition\") -> OnEvent trigger requires at least a tag or payload_struct"));
						RollbackTransition();
						return sol::lua_nil;
					}
				}
				else if (EventObj.valid() && EventObj != sol::lua_nil)
				{
					FString DescErr;
					if (!ApplyEventDescFromLua(Trans.RequiredEvent, EventObj, DescErr))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> invalid event payload: %s"), *DescErr));
						RollbackTransition();
						return sol::lua_nil;
					}
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				// OnDelegate trigger binding — accepts delegate_binding={source_state=..., source_node_type=..., source_index=..., source_property="MyDelegate"}
				if (Trigger == EStateTreeTransitionTrigger::OnDelegate)
				{
					sol::object DelegateObj = P.get<sol::object>("delegate_binding");
					if (!DelegateObj.valid() || !DelegateObj.is<sol::table>())
					{
						Session.Log(TEXT("[FAIL] add(\"transition\") -> OnDelegate trigger requires delegate_binding={source_state=..., source_node_type=..., source_index=..., source_property=\"MyDelegate\"}"));
						RollbackTransition();
						return sol::lua_nil;
					}
					sol::table D = DelegateObj.as<sol::table>();
					FString SrcState    = NeoLuaStr::ToFString(D.get_or<std::string>("source_state", ""));
					FString SrcNodeType = NeoLuaStr::ToFString(D.get_or<std::string>("source_node_type", ""));
					int32   SrcIdx     = D.get_or("source_index", 0);
					FString SrcProp    = NeoLuaStr::ToFString(D.get_or<std::string>("source_property", ""));
					if (SrcNodeType.IsEmpty() || SrcProp.IsEmpty())
					{
						Session.Log(TEXT("[FAIL] add(\"transition\") -> delegate_binding requires source_node_type and source_property"));
						RollbackTransition();
						return sol::lua_nil;
					}
					FStateTreeEditorNode* SourceNode = FindEditorNodeInST(ED, SrcState, SrcNodeType, SrcIdx);
					if (!SourceNode)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> delegate_binding source node not found (%s %s[%d])"), *SrcState, *SrcNodeType, SrcIdx));
						RollbackTransition();
						return sol::lua_nil;
					}
					FPropertyBindingPath SourcePath(SourceNode->ID);
					if (!SourcePath.FromString(SrcProp))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition\") -> delegate_binding invalid source property path '%s'"), *SrcProp));
						RollbackTransition();
						return sol::lua_nil;
					}
					FPropertyBindingPath TargetPath(Trans.ID, GET_MEMBER_NAME_CHECKED(FStateTreeTransition, DelegateListener));
					ED->AddPropertyBinding(SourcePath, TargetPath);
				}
#endif

				// Delay
				double Delay = P.get_or("delay", 0.0);
				if (Delay > 0.0)
				{
					Trans.bDelayTransition = true;
					Trans.DelayDuration = static_cast<float>(Delay);
				}

				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] add(\"transition\", state=\"%s\", trigger=\"%s\", target=\"%s\")"),
					*FState, UTF8_TO_TCHAR(TriggerStr.c_str()), UTF8_TO_TCHAR(TargetStr.c_str())));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("condition"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"condition\") -> {state=.., type=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string StateName = P.get_or<std::string>("state", "");
				std::string NodeType = P.get_or<std::string>("type", "");
				if (StateName.empty() || NodeType.empty()) { Session.Log(TEXT("[FAIL] add(\"condition\") -> state and type required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"condition\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeConditionBase::StaticStruct(), UStateTreeConditionBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"condition\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTCond", "Add StateTree Condition"));
				ED->Modify();
				State->Modify();
				FStateTreeEditorNode& Node = State->EnterConditions.AddDefaulted_GetRef();
				InitEditorNode(Node, ResolvedType, State);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"condition\", state=\"%s\", type=\"%s\")"), *FState, *ResolvedType.GetLogName()));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("transition_condition"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"transition_condition\") -> {state=.., transition_index=.., type=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string StateName = P.get_or<std::string>("state", "");
				std::string NodeType = P.get_or<std::string>("type", "");
				int32 TransIdx = P.get_or("transition_index", -1);
				if (StateName.empty() || NodeType.empty() || TransIdx < 0) { Session.Log(TEXT("[FAIL] add(\"transition_condition\") -> state, transition_index, and type required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition_condition\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				if (TransIdx >= State->Transitions.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition_condition\") -> transition_index %d out of range (%d)"), TransIdx, State->Transitions.Num()));
					return sol::lua_nil;
				}

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeConditionBase::StaticStruct(), UStateTreeConditionBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"transition_condition\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTTransCond", "Add StateTree Transition Condition"));
				ED->Modify();
				State->Modify();
				FStateTreeTransition& Trans = State->Transitions[TransIdx];
				FStateTreeEditorNode& Node = Trans.Conditions.AddDefaulted_GetRef();
				InitEditorNode(Node, ResolvedType, State);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"transition_condition\", state=\"%s\", transition_index=%d, type=\"%s\")"), *FState, TransIdx, *ResolvedType.GetLogName()));
				return sol::make_object(Lua, true);
			}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
			else if (FType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"consideration\") -> {state=.., type=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string StateName = P.get_or<std::string>("state", "");
				std::string NodeType = P.get_or<std::string>("type", "");
				if (StateName.empty() || NodeType.empty()) { Session.Log(TEXT("[FAIL] add(\"consideration\") -> state and type required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"consideration\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				FString FNodeType = NeoLuaStr::ToFString(NodeType);
				const FResolvedSTNodeType ResolvedType = FindSTNodeType(FNodeType, FStateTreeConsiderationBase::StaticStruct(), UStateTreeConsiderationBlueprintBase::StaticClass(), ED->Schema);
				if (!ResolvedType.IsValid()) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"consideration\") -> type '%s' not found"), *FNodeType)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTCons", "Add StateTree Consideration"));
				ED->Modify();
				State->Modify();
				FStateTreeEditorNode& Node = State->Considerations.AddDefaulted_GetRef();
				InitEditorNode(Node, ResolvedType, State);
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] add(\"consideration\", state=\"%s\", type=\"%s\")"), *FState, *ResolvedType.GetLogName()));
				return sol::make_object(Lua, true);
			}
#endif // ENGINE_MINOR_VERSION >= 7 (UStateTreeConsiderationBlueprintBase added in 5.7)
			else if (FType.Equals(TEXT("property_function"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"property_function\") -> params required: {type=.., target=.., target_property=.., output_property?}"));
					return sol::lua_nil;
				}
				sol::table P = Params.value();
				FString FunctionType = NeoLuaStr::ToFString(P.get_or<std::string>("type", ""));
				FString TargetSelector = NeoLuaStr::ToFString(P.get_or<std::string>("target", ""));
				FString TargetProperty = NeoLuaStr::ToFString(P.get_or<std::string>("target_property", ""));
				FString OutputPropertyName = NeoLuaStr::ToFString(P.get_or<std::string>("output_property", ""));

				if (FunctionType.IsEmpty() || TargetSelector.IsEmpty() || TargetProperty.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] add(\"property_function\") -> type, target, and target_property are required"));
					return sol::lua_nil;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				const UScriptStruct* FunctionStruct = FindSTPropertyFunctionStruct(FunctionType);
				if (!FunctionStruct)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> type '%s' not found"), *FunctionType));
					return sol::lua_nil;
				}
				if (ED->Schema && !ED->Schema->IsStructAllowed(FunctionStruct))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> type '%s' is not allowed by schema '%s'"), *FunctionStruct->GetName(), *GetNameSafe(ED->Schema)));
					return sol::lua_nil;
				}

				FString OutputError;
				const FProperty* OutputProperty = FindPropertyFunctionOutputProperty(FunctionStruct, OutputPropertyName, OutputError);
				if (!OutputProperty)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> %s"), *OutputError));
					return sol::lua_nil;
				}

				FResolvedBindable TargetResolved;
				FString ResolveError;
				if (!ResolveBindableSelector(ED, TargetSelector, TargetResolved, ResolveError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> target: %s"), *ResolveError));
					return sol::lua_nil;
				}

				FPropertyBindingPath TargetPath;
				TargetPath.SetStructID(TargetResolved.ID);
				if (!TargetPath.FromString(TargetProperty))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> malformed target property path '%s'"), *TargetProperty));
					return sol::lua_nil;
				}

				FString PathError;
				if (!ValidateBindingPropertyPath(TargetResolved.Struct, TargetPath, PathError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"property_function\") -> target %s"), *PathError));
					return sol::lua_nil;
				}

				FStateTreeEditorPropertyBindings* EditorBindings = ED->GetPropertyEditorBindings();
				if (!EditorBindings)
				{
					Session.Log(TEXT("[FAIL] add(\"property_function\") -> no property bindings collection on this StateTree"));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTPropertyFunction", "Add StateTree Property Function Binding"));
				ED->Modify();
				const FPropertyBindingPathSegment OutputSegment(OutputProperty->GetFName());
				const FPropertyBindingPath SourcePath = EditorBindings->AddFunctionBinding(FunctionStruct, { OutputSegment }, TargetPath);
				StateTreeFinalize(ST);

				sol::table Result = Lua.create_table();
				Result["source"] = TCHAR_TO_UTF8(*SourcePath.ToString());
				Result["source_struct_id"] = TCHAR_TO_UTF8(*SourcePath.GetStructID().ToString());
				Result["type"] = TCHAR_TO_UTF8(*FunctionStruct->GetName());
				Result["output_property"] = TCHAR_TO_UTF8(*OutputProperty->GetName());
				Result["target"] = TCHAR_TO_UTF8(*TargetResolved.Selector);
				Result["target_property"] = TCHAR_TO_UTF8(*TargetProperty);

				Session.Log(FString::Printf(TEXT("[OK] add(\"property_function\", type=\"%s\", %s.%s -> %s.%s)"),
					*FunctionStruct->GetName(), *SourcePath.GetStructID().ToString(), *OutputProperty->GetName(), *TargetResolved.Selector, *TargetProperty));
				return Result;
#else
				Session.Log(TEXT("[FAIL] add(\"property_function\") -> requires UE 5.6+ property binding APIs"));
				return sol::lua_nil;
#endif
			}
			else if (FType.Equals(TEXT("binding"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value())
				{
					Session.Log(TEXT("[FAIL] add(\"binding\") -> requires {source=\"<type>:<state>:<key>\", source_property=.., target=\"<type>:<state>:<key>\", target_property=..}. Legacy form (source_node_type/source_state/source_index/...) also accepted. Use list(\"binding_sources\") to discover valid selectors."));
					return sol::lua_nil;
				}
				sol::table P = Params.value();

				// New form: source/target are full selectors. Legacy form: separate fields.
				std::string SrcSelStr = P.get_or<std::string>("source", "");
				std::string TgtSelStr = P.get_or<std::string>("target", "");
				FString FSrcSel = NeoLuaStr::ToFString(SrcSelStr);
				FString FTgtSel = NeoLuaStr::ToFString(TgtSelStr);

				if (FSrcSel.IsEmpty())
				{
					std::string T  = P.get_or<std::string>("source_node_type", "");
					std::string St = P.get_or<std::string>("source_state", "");
					int32 Ix       = P.get_or("source_index", 0);
					if (!T.empty())
					{
						FSrcSel = FString::Printf(TEXT("%s:%s:%d"),
							*NeoLuaStr::ToFString(T), *NeoLuaStr::ToFString(St), Ix);
					}
				}
				if (FTgtSel.IsEmpty())
				{
					std::string T  = P.get_or<std::string>("target_node_type", "");
					std::string St = P.get_or<std::string>("target_state", "");
					int32 Ix       = P.get_or("target_index", 0);
					if (!T.empty())
					{
						FTgtSel = FString::Printf(TEXT("%s:%s:%d"),
							*NeoLuaStr::ToFString(T), *NeoLuaStr::ToFString(St), Ix);
					}
				}

				FString FSrcProp = NeoLuaStr::ToFString(P.get_or<std::string>("source_property", ""));
				FString FTgtProp = NeoLuaStr::ToFString(P.get_or<std::string>("target_property", ""));

				if (FSrcSel.IsEmpty() || FTgtSel.IsEmpty() || FSrcProp.IsEmpty() || FTgtProp.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] add(\"binding\") -> source, source_property, target, target_property all required (or legacy field set)"));
					return sol::lua_nil;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				FResolvedBindable SrcResolved, TgtResolved;
				FString ResolveError;
				if (!ResolveBindableSelector(ED, FSrcSel, SrcResolved, ResolveError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> source: %s"), *ResolveError));
					return sol::lua_nil;
				}
				if (!ResolveBindableSelector(ED, FTgtSel, TgtResolved, ResolveError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> target: %s"), *ResolveError));
					return sol::lua_nil;
				}

				FPropertyBindingPath SourcePath, TargetPath;
				SourcePath.SetStructID(SrcResolved.ID);
				TargetPath.SetStructID(TgtResolved.ID);
				if (!SourcePath.FromString(FSrcProp))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> malformed source property path '%s'"), *FSrcProp));
					return sol::lua_nil;
				}
				if (!TargetPath.FromString(FTgtProp))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> malformed target property path '%s'"), *FTgtProp));
					return sol::lua_nil;
				}

				FString PathError;
				if (!ValidateBindingPropertyPath(SrcResolved.Struct, SourcePath, PathError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> source %s"), *PathError));
					return sol::lua_nil;
				}
				if (!ValidateBindingPropertyPath(TgtResolved.Struct, TargetPath, PathError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> target %s"), *PathError));
					return sol::lua_nil;
				}

				FStateTreeEditorPropertyBindings* EditorBindings = ED->GetPropertyEditorBindings();
				if (!EditorBindings)
				{
					Session.Log(TEXT("[FAIL] add(\"binding\") -> no property bindings collection on this StateTree"));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTBinding", "Add StateTree Property Binding"));
				ED->Modify();
				EditorBindings->AddBinding(SourcePath, TargetPath);

				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] add(\"binding\", %s.%s -> %s.%s)"),
					*SrcResolved.Selector, *FSrcProp, *TgtResolved.Selector, *FTgtProp));
				return sol::make_object(Lua, true);
#else
				// 5.5 fallback: only legacy editor-node sources are reachable. Resolve via
				// FindEditorNodeInST and use the FString-overload AddPropertyBinding.
				TArray<FString> SrcParts, TgtParts;
				FSrcSel.ParseIntoArray(SrcParts, TEXT(":"), /*CullEmpty=*/false);
				FTgtSel.ParseIntoArray(TgtParts, TEXT(":"), /*CullEmpty=*/false);
				if (SrcParts.Num() != 3 || TgtParts.Num() != 3)
				{
					Session.Log(TEXT("[FAIL] add(\"binding\") -> invalid selector format (expected 'type:state:key')"));
					return sol::lua_nil;
				}
				int32 SrcIndex = 0; LexFromString(SrcIndex, *SrcParts[2]);
				int32 TgtIndex = 0; LexFromString(TgtIndex, *TgtParts[2]);
				FStateTreeEditorNode* SourceNode = FindEditorNodeInST(ED, SrcParts[1], SrcParts[0], SrcIndex);
				FStateTreeEditorNode* TargetNode = FindEditorNodeInST(ED, TgtParts[1], TgtParts[0], TgtIndex);
				if (!SourceNode) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> source node not found (%s) — non-node sources require UE 5.6+"), *FSrcSel)); return sol::lua_nil; }
				if (!TargetNode) { Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> target node not found (%s) — non-node sources require UE 5.6+"), *FTgtSel)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTBinding", "Add StateTree Property Binding"));
				ED->Modify();
				if (!ED->AddPropertyBinding(*SourceNode, FSrcProp, *TargetNode, FTgtProp))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"binding\") -> failed to bind %s.%s -> %s.%s"), *FSrcSel, *FSrcProp, *FTgtSel, *FTgtProp));
					return sol::lua_nil;
				}
				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] add(\"binding\", %s.%s -> %s.%s)"), *FSrcSel, *FSrcProp, *FTgtSel, *FTgtProp));
				return sol::make_object(Lua, true);
#endif
			}
			else if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase))
			{
				if (!Params.has_value()) { Session.Log(TEXT("[FAIL] add(\"parameter\") -> {name=.., type=..} required")); return sol::lua_nil; }
				sol::table P = Params.value();
				std::string ParamName = P.get_or<std::string>("name", "");
				std::string StateName = P.get_or<std::string>("state", "");

				if (ParamName.empty()) { Session.Log(TEXT("[FAIL] add(\"parameter\") -> name required")); return sol::lua_nil; }

				// Type spec: either a scalar type string ("Float") or a descriptor table
				// {type="Object", class="Texture2D"} / {type="Struct", struct="Vector"} / etc.
				// Plus optional container="Array"|"Set".
				sol::object TypeSpec = P.get<sol::object>("type");
				if (!TypeSpec.valid() || TypeSpec == sol::lua_nil)
				{
					Session.Log(TEXT("[FAIL] add(\"parameter\") -> type required (scalar string or {type=..., class=/struct=/enum=..., container=..})"));
					return sol::lua_nil;
				}

				FString FParamName = NeoLuaStr::ToFString(ParamName);
				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* ParamState = FStateName.IsEmpty() ? nullptr : FindStateInEditor(ED, FStateName);
				if (!FStateName.IsEmpty() && !ParamState)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\") -> state '%s' not found"), *FStateName));
					return sol::lua_nil;
				}

				FString BagError;
				FInstancedPropertyBag* Bag = GetParameterBag(ED, FStateName, BagError);
				if (!Bag)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\") -> %s"), *BagError));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "AddSTParam", "Add StateTree Parameter"));
				ED->Modify();

				FString AddError;
				if (!NeoLuaProperty::AddPropertyBagProperty(*Bag, FName(*FParamName), TypeSpec, AddError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] add(\"parameter\") -> failed to add '%s' (%s)"), *FParamName, *AddError));
					return sol::lua_nil;
				}

				sol::object ParamValue = P.get<sol::object>("value");
				if (ParamValue.valid() && ParamValue != sol::lua_nil)
				{
					FString SetError;
					if (!NeoLuaProperty::SetPropertyBagValue(*Bag, FName(*FParamName), ParamValue, SetError))
					{
						Session.Log(FString::Printf(TEXT("[WARN] add(\"parameter\") -> added '%s' but could not set value: %s"), *FParamName, *SetError));
					}
				}

				NotifyStateTreeParametersChanged(ST, ED, ParamState);
				StateTreeFinalize(ST);
				FString Location = FStateName.IsEmpty() ? TEXT("global") : FString::Printf(TEXT("state %s"), *FStateName);
				Session.Log(FString::Printf(TEXT("[OK] add(\"parameter\", name=\"%s\", location=%s)"), *FParamName, *Location));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] add(\"%s\") -> unknown type. Valid: state, task, evaluator, global_task, transition, condition, transition_condition, consideration, property_function, binding, parameter"), *FType));
			return sol::lua_nil;
		});

		// ---- remove(type, id) ----
		AssetObj.set_function("remove", [ResolveST, &Session](sol::table /*self*/,
			const std::string& Type, sol::object Id, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			FString FType = NeoLuaStr::ToFString(Type);

			if (FType.Equals(TEXT("state"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<std::string>()) { Session.Log(TEXT("[FAIL] remove(\"state\") -> name required")); return sol::lua_nil; }
				FString Name = NeoLuaStr::ToFString(Id.as<std::string>());

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTState", "Remove StateTree State"));
				ED->Modify();

				// Check root subtrees first
				for (int32 i = ED->SubTrees.Num() - 1; i >= 0; i--)
				{
					if (ED->SubTrees[i] && ED->SubTrees[i]->Name.ToString().Equals(Name, ESearchCase::IgnoreCase))
					{
						UStateTreeState* Removed = ED->SubTrees[i];
						ED->SubTrees.RemoveAt(i);
						Removed->Parent = nullptr;
						StateTreeFinalize(ST);
						Session.Log(FString::Printf(TEXT("[OK] remove(\"state\", \"%s\")"), *Name));
						return sol::make_object(Lua, true);
					}
				}

				UStateTreeState* State = FindStateInEditor(ED, Name);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"state\") -> '%s' not found"), *Name)); return sol::lua_nil; }
				if (State->Parent)
				{
					State->Parent->Modify();
					State->Parent->Children.Remove(State);
					State->Parent = nullptr;
					StateTreeFinalize(ST);
					Session.Log(FString::Printf(TEXT("[OK] remove(\"state\", \"%s\")"), *Name));
					return sol::make_object(Lua, true);
				}
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"state\") -> state '%s' is still parented somewhere unexpected. Re-run list(\"states\") to confirm its current parent, then retry with the current hierarchy."), *Name));
				return sol::lua_nil;
			}
			else if (FType.Equals(TEXT("evaluator"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<int>()) { Session.Log(TEXT("[FAIL] remove(\"evaluator\") -> index required")); return sol::lua_nil; }
				int32 Idx = Id.as<int>();
				if (Idx < 0 || Idx >= ED->Evaluators.Num()) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"evaluator\") -> index %d out of range (%d)"), Idx, ED->Evaluators.Num())); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTEval", "Remove StateTree Evaluator"));
				ED->Modify();
				ED->Evaluators.RemoveAt(Idx);
				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"evaluator\", %d)"), Idx));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("global_task"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<int>()) { Session.Log(TEXT("[FAIL] remove(\"global_task\") -> index required")); return sol::lua_nil; }
				int32 Idx = Id.as<int>();
				if (Idx < 0 || Idx >= ED->GlobalTasks.Num()) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"global_task\") -> index %d out of range (%d)"), Idx, ED->GlobalTasks.Num())); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTGTask", "Remove StateTree Global Task"));
				ED->Modify();
				ED->GlobalTasks.RemoveAt(Idx);
				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"global_task\", %d)"), Idx));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("transition_condition"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<sol::table>()) { Session.Log(TEXT("[FAIL] remove(\"transition_condition\") -> {state=.., transition_index=.., condition_index=..} required")); return sol::lua_nil; }
				sol::table T = Id.as<sol::table>();
				std::string StateName = T.get_or<std::string>("state", "");
				int32 TransIdx = T.get_or("transition_index", -1);
				int32 CondIdx = T.get_or("condition_index", -1);
				if (StateName.empty() || TransIdx < 0 || CondIdx < 0) { Session.Log(TEXT("[FAIL] remove(\"transition_condition\") -> state, transition_index, and condition_index required")); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"transition_condition\") -> state '%s' not found"), *FState)); return sol::lua_nil; }

				if (TransIdx >= State->Transitions.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"transition_condition\") -> transition_index %d out of range (%d)"), TransIdx, State->Transitions.Num()));
					return sol::lua_nil;
				}

				FStateTreeTransition& Trans = State->Transitions[TransIdx];
				if (CondIdx >= Trans.Conditions.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"transition_condition\") -> condition_index %d out of range (%d)"), CondIdx, Trans.Conditions.Num()));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTTransCond", "Remove StateTree Transition Condition"));
				ED->Modify();
				Trans.Conditions.RemoveAt(CondIdx);
				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"transition_condition\", state=\"%s\", transition_index=%d, condition_index=%d)"), *FState, TransIdx, CondIdx));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("binding"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<sol::table>())
				{
					Session.Log(TEXT("[FAIL] remove(\"binding\") -> {target=\"<type>:<state>:<key>\", property=..} required (or legacy {state, node_type, index, property})"));
					return sol::lua_nil;
				}
				sol::table T = Id.as<sol::table>();
				std::string Property = T.get_or<std::string>("property", "");
				std::string TgtSelStr = T.get_or<std::string>("target", "");
				FString FTgtSel = NeoLuaStr::ToFString(TgtSelStr);

				if (FTgtSel.IsEmpty())
				{
					std::string Ty = T.get_or<std::string>("node_type", "");
					std::string St = T.get_or<std::string>("state", "");
					int32 Ix       = T.get_or("index", 0);
					if (!Ty.empty())
					{
						FTgtSel = FString::Printf(TEXT("%s:%s:%d"),
							*NeoLuaStr::ToFString(Ty), *NeoLuaStr::ToFString(St), Ix);
					}
				}

				if (FTgtSel.IsEmpty() || Property.empty())
				{
					Session.Log(TEXT("[FAIL] remove(\"binding\") -> target and property required"));
					return sol::lua_nil;
				}

				FString FProperty = NeoLuaStr::ToFString(Property);

				FStateTreeEditorPropertyBindings* Bindings = ED->GetPropertyEditorBindings();
				if (!Bindings)
				{
					Session.Log(TEXT("[FAIL] remove(\"binding\") -> no property bindings available on this StateTree"));
					return sol::lua_nil;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				FResolvedBindable TgtResolved;
				FString ResolveError;
				if (!ResolveBindableSelector(ED, FTgtSel, TgtResolved, ResolveError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> target: %s"), *ResolveError));
					return sol::lua_nil;
				}

				FPropertyBindingPath TargetPath;
				TargetPath.SetStructID(TgtResolved.ID);
				if (!TargetPath.FromString(FProperty))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> malformed target property path '%s'"), *FProperty));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTBinding", "Remove StateTree Property Binding"));
				ED->Modify();
				const bool bHadBinding = Bindings->HasBinding(TargetPath);
				Bindings->RemoveBindings(TargetPath);

				if (bHadBinding)
				{
					StateTreeFinalize(ST);
					Session.Log(FString::Printf(TEXT("[OK] remove(\"binding\", %s.%s)"), *TgtResolved.Selector, *FProperty));
					return sol::make_object(Lua, true);
				}
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> no binding found for %s.%s"), *TgtResolved.Selector, *FProperty));
				return sol::lua_nil;
#else
				// 5.5 fallback — editor-node targets only.
				TArray<FString> Parts;
				FTgtSel.ParseIntoArray(Parts, TEXT(":"), /*CullEmpty=*/false);
				if (Parts.Num() != 3)
				{
					Session.Log(TEXT("[FAIL] remove(\"binding\") -> invalid selector format"));
					return sol::lua_nil;
				}
				int32 Idx = 0; LexFromString(Idx, *Parts[2]);
				FStateTreeEditorNode* Node = FindEditorNodeInST(ED, Parts[1], Parts[0], Idx);
				if (!Node) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> node not found (%s)"), *FTgtSel)); return sol::lua_nil; }

				FPropertyBindingPath TargetPath;
				FString BindingError;
				if (!BuildStateTreeBindingTargetPath(Node->ID, FProperty, TargetPath, BindingError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> %s"), *BindingError));
					return sol::lua_nil;
				}
				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTBinding", "Remove StateTree Property Binding"));
				ED->Modify();
				Session.Log(FString::Printf(TEXT("[FAIL] remove(\"binding\") -> requires UE 5.6+ for HasBinding/RemoveBindings on the path collection")));
				return sol::lua_nil;
#endif
			}
			else if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase))
			{
				if (!Id.is<sol::table>()) { Session.Log(TEXT("[FAIL] remove(\"parameter\") -> {name=..} required")); return sol::lua_nil; }
				sol::table T = Id.as<sol::table>();
				std::string ParamName = T.get_or<std::string>("name", "");
				std::string StateName = T.get_or<std::string>("state", "");

				if (ParamName.empty()) { Session.Log(TEXT("[FAIL] remove(\"parameter\") -> name required")); return sol::lua_nil; }

				FString FParamName = NeoLuaStr::ToFString(ParamName);
				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* ParamState = FStateName.IsEmpty() ? nullptr : FindStateInEditor(ED, FStateName);
				if (!FStateName.IsEmpty() && !ParamState)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"parameter\") -> state '%s' not found"), *FStateName));
					return sol::lua_nil;
				}

				FString BagError;
				FInstancedPropertyBag* Bag = GetParameterBag(ED, FStateName, BagError);
				if (!Bag)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"parameter\") -> %s"), *BagError));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTParam", "Remove StateTree Parameter"));
				ED->Modify();

				FString ParameterError;
				if (!TryRemoveStateTreeParameter(Bag, FName(*FParamName), ParameterError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] remove(\"parameter\") -> failed to remove '%s' (%s)"), *FParamName, *ParameterError));
					return sol::lua_nil;
				}

				NotifyStateTreeParametersChanged(ST, ED, ParamState);
				StateTreeFinalize(ST);
				FString Location = FStateName.IsEmpty() ? TEXT("global") : FString::Printf(TEXT("state %s"), *FStateName);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"parameter\", name=\"%s\", location=%s)"), *FParamName, *Location));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase) ||
					 FType.Equals(TEXT("transition"), ESearchCase::IgnoreCase) ||
					 FType.Equals(TEXT("condition"), ESearchCase::IgnoreCase) ||
					 FType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase))
			{
				// These require {state, index} table
				if (!Id.is<sol::table>()) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> {state=.., index=..} required"), *FType)); return sol::lua_nil; }
				sol::table T = Id.as<sol::table>();
				std::string StateName = T.get_or<std::string>("state", "");
				int32 Idx = T.get_or("index", -1);
				if (StateName.empty() || Idx < 0) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> state and index required"), *FType)); return sol::lua_nil; }

				FString FState = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FState);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> state '%s' not found"), *FType, *FState)); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "RemSTNode", "Remove StateTree Node"));
				ED->Modify();

				TArray<FStateTreeEditorNode>* Arr = nullptr;
				TArray<FStateTreeTransition>* TransArr = nullptr;

				if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase)) Arr = &State->Tasks;
				else if (FType.Equals(TEXT("condition"), ESearchCase::IgnoreCase)) Arr = &State->EnterConditions;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
				else if (FType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase)) Arr = &State->Considerations;
#endif // ENGINE_MINOR_VERSION >= 5
				else if (FType.Equals(TEXT("transition"), ESearchCase::IgnoreCase)) TransArr = &State->Transitions;

				if (Arr)
				{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
					if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase) && StateTreeUsesSingleTask(ED))
					{
						if (Idx != 0 || !State->SingleTask.Node.IsValid())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] remove(\"task\") -> index %d out of range (%d)"), Idx, GetStateTaskCount(ED, State)));
							return sol::lua_nil;
						}
						State->SingleTask.Reset();
						State->Tasks.Reset();
					}
					else
#endif
					{
						if (Idx >= Arr->Num()) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> index %d out of range (%d)"), *FType, Idx, Arr->Num())); return sol::lua_nil; }
						Arr->RemoveAt(Idx);
					}
				}
				else if (TransArr)
				{
					if (Idx >= TransArr->Num()) { Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> index %d out of range (%d)"), *FType, Idx, TransArr->Num())); return sol::lua_nil; }
					TransArr->RemoveAt(Idx);
				}

				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] remove(\"%s\", state=\"%s\", index=%d)"), *FType, *FState, Idx));
				return sol::make_object(Lua, true);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] remove(\"%s\") -> unknown type"), *FType));
			return sol::lua_nil;
		});

		// ---- list(type?, opts?) ----
		AssetObj.set_function("list", [ResolveST, &Session](sol::table self,
			sol::optional<std::string> TypeOpt, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			FString FType = NeoLuaStr::ToFStringOpt(TypeOpt, TEXT("all"));

			// Extract optional state filter
			FString StateFilter;
			if (OptsOpt.has_value())
			{
				std::string SF = OptsOpt.value().get_or<std::string>("state", "");
				if (!SF.empty()) StateFilter = NeoLuaStr::ToFString(SF);
			}

			if (FType.Equals(TEXT("all"), ESearchCase::IgnoreCase))
			{
				sol::protected_function InfoFn = self["info"];
				if (InfoFn.valid()) return InfoFn(self);
				return sol::lua_nil;
			}

			if (FType.EndsWith(TEXT("_properties"), ESearchCase::IgnoreCase))
			{
				FStateTreeEditorNode* EditorNode = nullptr;
				FString NodeLocation;
				FString Error;
				if (!ResolveNodeForPropertyList(ED, FType, OptsOpt, EditorNode, NodeLocation, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> %s"), *FType, *Error));
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();
				int32 Idx = 1;

				AppendPropertyRowsForStruct(Lua, Result, Idx, EditorNode->Node.GetScriptStruct(), TEXT("node"), EditorNode->Node.GetMemory());
				AppendPropertyRowsForStruct(Lua, Result, Idx, EditorNode->Instance.GetScriptStruct(), TEXT("instance"), EditorNode->Instance.GetMemory());
				if (EditorNode->InstanceObject)
				{
					AppendPropertyRowsForStruct(Lua, Result, Idx, EditorNode->InstanceObject->GetClass(), TEXT("instance_object"), EditorNode->InstanceObject);
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				AppendPropertyRowsForStruct(Lua, Result, Idx, EditorNode->ExecutionRuntimeData.GetScriptStruct(), TEXT("execution_runtime"), EditorNode->ExecutionRuntimeData.GetMemory());
#endif
				if (FType.Contains(TEXT("condition"), ESearchCase::IgnoreCase) ||
					FType.Contains(TEXT("consideration"), ESearchCase::IgnoreCase))
				{
					AppendPropertyRow(Lua, Result, Idx, TEXT("editor_node"), TEXT("ExpressionOperand"), TEXT("EStateTreeExpressionOperand"), true, true, true);
					AppendPropertyRow(Lua, Result, Idx, TEXT("editor_node"), TEXT("ExpressionIndent"), TEXT("uint8"), true, true, true);
					AppendPropertyRow(Lua, Result, Idx, TEXT("editor_node"), TEXT("operand"), TEXT("EStateTreeExpressionOperand"), true, true, true);
					AppendPropertyRow(Lua, Result, Idx, TEXT("editor_node"), TEXT("indent"), TEXT("uint8"), true, true, true);
				}

				Session.Log(FString::Printf(TEXT("[OK] list(\"%s\", %s) -> %d"), *FType, *NodeLocation, Idx - 1));
				return Result;
			}

			if (FType.Contains(TEXT("state"), ESearchCase::IgnoreCase) && !FType.Contains(TEXT("type")))
			{
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				for (UStateTreeState* Sub : ED->SubTrees)
					CollectStatesRecursive(ED, Sub, Lua, Result, Idx);
				Session.Log(FString::Printf(TEXT("[OK] list(\"states\") -> %d"), Idx - 1));
				return Result;
			}

			if (FType.Equals(TEXT("linked_parameters"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("linked_parameter_overrides"), ESearchCase::IgnoreCase))
			{
				if (StateFilter.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] list(\"linked_parameters\") -> state required"));
					return sol::lua_nil;
				}

				UStateTreeState* State = FindStateInEditor(ED, StateFilter);
				if (!State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"linked_parameters\") -> state '%s' not found"), *StateFilter));
					return sol::lua_nil;
				}

				if (State->Type != EStateTreeStateType::Linked && State->Type != EStateTreeStateType::LinkedAsset)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"linked_parameters\") -> state '%s' is not linked"), *StateFilter));
					return sol::lua_nil;
				}

				const FInstancedPropertyBag* DefaultParameters = State->GetDefaultParameters();
				if (!DefaultParameters)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"linked_parameters\") -> state '%s' has no linked default parameter bag"), *StateFilter));
					return sol::lua_nil;
				}

				const UPropertyBag* BagStruct = State->Parameters.Parameters.GetPropertyBagStruct();
				if (!BagStruct)
				{
					State->UpdateParametersFromLinkedSubtree();
					BagStruct = State->Parameters.Parameters.GetPropertyBagStruct();
				}

				sol::table Result = Lua.create_table();
				if (BagStruct)
				{
					int32 Idx = 1;
					for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
					{
						sol::table E = Lua.create_table();
						E["name"] = TCHAR_TO_UTF8(*Desc.Name.ToString());
						E["type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(Desc.ValueType));
						E["id"] = TCHAR_TO_UTF8(*Desc.ID.ToString());
						E["overridden"] = State->IsParametersPropertyOverridden(Desc.ID);

						FString ValueStr;
						if (ExportPropertyBagValue(State->Parameters.Parameters, Desc.Name, ValueStr))
						{
							E["value"] = TCHAR_TO_UTF8(*ValueStr);
						}

						FString DefaultValueStr;
						if (ExportPropertyBagValue(*DefaultParameters, Desc.Name, DefaultValueStr))
						{
							E["default_value"] = TCHAR_TO_UTF8(*DefaultValueStr);
						}

						Result[Idx++] = E;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"linked_parameters\", state=\"%s\") -> %d"), *StateFilter, Idx - 1));
				}
				else
				{
					Session.Log(FString::Printf(TEXT("[OK] list(\"linked_parameters\", state=\"%s\") -> 0"), *StateFilter));
				}
				return Result;
			}

			if (FType.Contains(TEXT("evaluator"), ESearchCase::IgnoreCase) && !FType.Contains(TEXT("type")))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < ED->Evaluators.Num(); i++)
				{
					sol::table E = Lua.create_table();
					E["index"] = i;
					FillEditorNodeTypeFields(E, ED->Evaluators[i]);
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"evaluators\") -> %d"), ED->Evaluators.Num()));
				return Result;
			}

			if (FType.Contains(TEXT("global_task"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				for (int32 i = 0; i < ED->GlobalTasks.Num(); i++)
				{
					sol::table E = Lua.create_table();
					E["index"] = i;
					FillEditorNodeTypeFields(E, ED->GlobalTasks[i]);
					Result[i + 1] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"global_tasks\") -> %d"), ED->GlobalTasks.Num()));
				return Result;
			}

			// Schema discovery
			if (FType.Equals(TEXT("schemas"), ESearchCase::IgnoreCase))
			{
				LoadKnownStateTreeSchemaClasses();
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				TSet<UClass*> SchemaClasses;
				for (TObjectIterator<UClass> It; It; ++It)
				{
					SchemaClasses.Add(*It);
				}
				TArray<UClass*> DerivedClasses;
				GetDerivedClasses(UStateTreeSchema::StaticClass(), DerivedClasses, true);
				for (UClass* DerivedClass : DerivedClasses)
				{
					SchemaClasses.Add(DerivedClass);
				}

				for (UClass* Class : SchemaClasses)
				{
					if (!Class) continue;
					if (!Class->IsChildOf(UStateTreeSchema::StaticClass())) continue;
					if (Class->HasAnyClassFlags(CLASS_Abstract)) continue;
					if (Class == UStateTreeSchema::StaticClass()) continue;
					sol::table E = Lua.create_table();
					E["name"] = TCHAR_TO_UTF8(*Class->GetName());
					FString DisplayName = Class->GetDisplayNameText().ToString();
					if (!DisplayName.IsEmpty() && !DisplayName.Equals(Class->GetName()))
						E["display_name"] = TCHAR_TO_UTF8(*DisplayName);
					Result[Idx++] = E;
				}
				Session.Log(FString::Printf(TEXT("[OK] list(\"schemas\") -> %d"), Idx - 1));
				return Result;
			}

			// Type discovery: task_types, condition_types, evaluator_types, consideration_types, property_function_types
			if (FType.Contains(TEXT("type"), ESearchCase::IgnoreCase))
			{
				const UScriptStruct* BaseStruct = nullptr;
				const UClass* BaseClass = nullptr;
				if (FType.Contains(TEXT("task"))) BaseStruct = FStateTreeTaskBase::StaticStruct();
				else if (FType.Contains(TEXT("condition"))) { BaseStruct = FStateTreeConditionBase::StaticStruct(); BaseClass = UStateTreeConditionBlueprintBase::StaticClass(); }
				else if (FType.Contains(TEXT("evaluator"))) { BaseStruct = FStateTreeEvaluatorBase::StaticStruct(); BaseClass = UStateTreeEvaluatorBlueprintBase::StaticClass(); }
				else if (FType.Contains(TEXT("property_function"))) BaseStruct = FStateTreePropertyFunctionBase::StaticStruct();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				else if (FType.Contains(TEXT("consideration"))) { BaseStruct = FStateTreeConsiderationBase::StaticStruct(); BaseClass = UStateTreeConsiderationBlueprintBase::StaticClass(); }
#endif // ENGINE_MINOR_VERSION >= 7
				if (FType.Contains(TEXT("task"))) BaseClass = UStateTreeTaskBlueprintBase::StaticClass();

				if (!BaseStruct) { Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown discovery type"), *FType)); return sol::lua_nil; }

					const UStateTreeSchema* Schema = ED->Schema;
					sol::table Result = Lua.create_table();
					int32 Idx = 1;
					TSet<const UScriptStruct*> SeenStructs;
					TSet<const UClass*> SeenClasses;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
					if (TSharedPtr<FStateTreeNodeClassCache> ClassCache = FStateTreeEditorModule::GetModule().GetNodeClassCache())
#else
					FStateTreeEditorModule& STEdModule = FModuleManager::LoadModuleChecked<FStateTreeEditorModule>(TEXT("StateTreeEditorModule"));
					if (TSharedPtr<FStateTreeNodeClassCache> ClassCache = STEdModule.GetNodeClassCache())
#endif
				{
					TArray<TSharedPtr<FStateTreeNodeClassData>> StructNodes;
					ClassCache->GetScripStructs(BaseStruct, StructNodes);
					for (const TSharedPtr<FStateTreeNodeClassData>& Data : StructNodes)
					{
							const UScriptStruct* Struct = Data.IsValid() ? Data->GetScriptStruct(true) : nullptr;
							if (!IsUsableSTNativeNode(Struct, BaseStruct, Schema)) continue;
							if (BaseStruct == FStateTreePropertyFunctionBase::StaticStruct() && Struct == FStateTreePropertyFunctionCommonBase::StaticStruct()) continue;
							AppendNativeSTType(Lua, Result, Idx, SeenStructs, Struct);
						}

						for (TObjectIterator<UScriptStruct> It; It; ++It)
						{
							UScriptStruct* Struct = *It;
							if (!IsUsableSTNativeNode(Struct, BaseStruct, Schema)) continue;
							if (BaseStruct == FStateTreePropertyFunctionBase::StaticStruct() && Struct == FStateTreePropertyFunctionCommonBase::StaticStruct()) continue;
							AppendNativeSTType(Lua, Result, Idx, SeenStructs, Struct);
						}

						if (BaseClass)
						{
							TArray<TSharedPtr<FStateTreeNodeClassData>> ClassNodes;
							ClassCache->GetClasses(BaseClass, ClassNodes);
						for (const TSharedPtr<FStateTreeNodeClassData>& Data : ClassNodes)
						{
								UClass* Class = Data.IsValid() ? Data->GetClass(true) : nullptr;
								if (!IsUsableSTBlueprintNode(Class, BaseClass, Schema)) continue;
								AppendBlueprintSTType(Lua, Result, Idx, SeenClasses, Class);
							}

							for (TObjectIterator<UClass> It; It; ++It)
							{
								UClass* Class = *It;
								if (!IsUsableSTBlueprintNode(Class, BaseClass, Schema)) continue;
								AppendBlueprintSTType(Lua, Result, Idx, SeenClasses, Class);
							}
						}
					}
					else
					{
					for (TObjectIterator<UScriptStruct> It; It; ++It)
					{
							UScriptStruct* Struct = *It;
							if (!IsUsableSTNativeNode(Struct, BaseStruct, Schema)) continue;
							if (BaseStruct == FStateTreePropertyFunctionBase::StaticStruct() && Struct == FStateTreePropertyFunctionCommonBase::StaticStruct()) continue;
							AppendNativeSTType(Lua, Result, Idx, SeenStructs, Struct);
						}

						if (BaseClass)
						{
							for (TObjectIterator<UClass> It; It; ++It)
							{
								UClass* Class = *It;
								if (!IsUsableSTBlueprintNode(Class, BaseClass, Schema)) continue;
								AppendBlueprintSTType(Lua, Result, Idx, SeenClasses, Class);
							}
						}
					}
				Session.Log(FString::Printf(TEXT("[OK] list(\"%s\") -> %d types"), *FType, Idx - 1));
				return Result;
			}

			// Per-state listing: tasks, transitions, enter_conditions, considerations
			if (!StateFilter.IsEmpty() &&
				(FType.Equals(TEXT("tasks"), ESearchCase::IgnoreCase) ||
				 FType.Equals(TEXT("transitions"), ESearchCase::IgnoreCase) ||
				 FType.Equals(TEXT("enter_conditions"), ESearchCase::IgnoreCase) ||
				 FType.Equals(TEXT("conditions"), ESearchCase::IgnoreCase) ||
				 FType.Equals(TEXT("considerations"), ESearchCase::IgnoreCase)))
			{
				UStateTreeState* State = FindStateInEditor(ED, StateFilter);
				if (!State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> state '%s' not found"), *FType, *StateFilter));
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();

				if (FType.Equals(TEXT("tasks"), ESearchCase::IgnoreCase))
				{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
					if (StateTreeUsesSingleTask(ED))
					{
						if (const FStateTreeEditorNode* SingleTask = FindStateTaskNode(ED, State, 0))
						{
							sol::table E = Lua.create_table();
							E["index"] = 0;
							FillEditorNodeTypeFields(E, *SingleTask);
							E["id"] = TCHAR_TO_UTF8(*SingleTask->ID.ToString());
							Result[1] = E;
						}
						Session.Log(FString::Printf(TEXT("[OK] list(\"tasks\", state=\"%s\") -> %d"), *StateFilter, GetStateTaskCount(ED, State)));
					}
					else
#endif
					{
						for (int32 i = 0; i < State->Tasks.Num(); i++)
						{
							sol::table E = Lua.create_table();
							E["index"] = i;
							FillEditorNodeTypeFields(E, State->Tasks[i]);
							E["id"] = TCHAR_TO_UTF8(*State->Tasks[i].ID.ToString());
							Result[i + 1] = E;
						}
						Session.Log(FString::Printf(TEXT("[OK] list(\"tasks\", state=\"%s\") -> %d"), *StateFilter, State->Tasks.Num()));
					}
				}
				else if (FType.Equals(TEXT("transitions"), ESearchCase::IgnoreCase))
				{
					for (int32 i = 0; i < State->Transitions.Num(); i++)
					{
						sol::table E = Lua.create_table();
						E["index"] = i;
						E["trigger"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->Transitions[i].Trigger));
						E["priority"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->Transitions[i].Priority));
						E["enabled"] = State->Transitions[i].bTransitionEnabled;
						E["has_delay"] = State->Transitions[i].bDelayTransition;
						if (State->Transitions[i].bDelayTransition)
						{
							E["delay_duration"] = State->Transitions[i].DelayDuration;
							E["delay_random_variance"] = State->Transitions[i].DelayRandomVariance;
						}
						E["conditions"] = State->Transitions[i].Conditions.Num();
						E["target_type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->Transitions[i].State.LinkType));
						if (State->Transitions[i].State.Name != NAME_None)
						{
							FString TargetName = State->Transitions[i].State.Name.ToString();
							E["target_name"] = TCHAR_TO_UTF8(*TargetName);
							E["target"] = TCHAR_TO_UTF8(*TargetName); // alias for convenience
						}
						Result[i + 1] = E;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"transitions\", state=\"%s\") -> %d"), *StateFilter, State->Transitions.Num()));
				}
				else if (FType.Equals(TEXT("enter_conditions"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("conditions"), ESearchCase::IgnoreCase))
				{
					for (int32 i = 0; i < State->EnterConditions.Num(); i++)
					{
						sol::table E = Lua.create_table();
						E["index"] = i;
						FillEditorNodeTypeFields(E, State->EnterConditions[i]);
						E["id"] = TCHAR_TO_UTF8(*State->EnterConditions[i].ID.ToString());
						E["operand"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->EnterConditions[i].ExpressionOperand));
						E["indent"] = static_cast<int32>(State->EnterConditions[i].ExpressionIndent);
						Result[i + 1] = E;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"enter_conditions\", state=\"%s\") -> %d"), *StateFilter, State->EnterConditions.Num()));
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
				else if (FType.Equals(TEXT("considerations"), ESearchCase::IgnoreCase))
				{
					for (int32 i = 0; i < State->Considerations.Num(); i++)
					{
						sol::table E = Lua.create_table();
						E["index"] = i;
						FillEditorNodeTypeFields(E, State->Considerations[i]);
						E["id"] = TCHAR_TO_UTF8(*State->Considerations[i].ID.ToString());
						E["operand"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(State->Considerations[i].ExpressionOperand));
						E["indent"] = static_cast<int32>(State->Considerations[i].ExpressionIndent);
						Result[i + 1] = E;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"considerations\", state=\"%s\") -> %d"), *StateFilter, State->Considerations.Num()));
				}
#endif // ENGINE_MINOR_VERSION >= 5

				return Result;
			}

			// Parameter listing
			if (FType.Equals(TEXT("parameters"), ESearchCase::IgnoreCase) || FType.Equals(TEXT("params"), ESearchCase::IgnoreCase))
			{
				FString BagError;
				FInstancedPropertyBag* Bag = GetParameterBag(ED, StateFilter, BagError);
				if (!Bag)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"parameters\") -> %s"), *BagError));
					return sol::lua_nil;
				}

				sol::table Result = Lua.create_table();
				const UPropertyBag* BagStruct = Bag->GetPropertyBagStruct();
				if (BagStruct)
				{
					int32 Idx = 1;
					for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
					{
						sol::table E = Lua.create_table();
						E["name"] = TCHAR_TO_UTF8(*Desc.Name.ToString());
						E["type"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(Desc.ValueType));

						// Export current value as string
						const uint8* BagMemory = Bag->GetValue().GetMemory();
						if (BagMemory)
						{
							const FProperty* Prop = BagStruct->FindPropertyByName(Desc.Name);
							if (Prop)
							{
								FString ValueStr;
								const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(BagMemory);
								if (ValuePtr)
								{
									Prop->ExportTextItem_Direct(ValueStr, ValuePtr, nullptr, nullptr, PPF_None);
									E["value"] = TCHAR_TO_UTF8(*ValueStr);
								}
							}
						}
						Result[Idx++] = E;
					}
					FString Location = StateFilter.IsEmpty() ? TEXT("global") : FString::Printf(TEXT("state %s"), *StateFilter);
					Session.Log(FString::Printf(TEXT("[OK] list(\"parameters\", %s) -> %d"), *Location, Idx - 1));
				}
				else
				{
					FString Location = StateFilter.IsEmpty() ? TEXT("global") : FString::Printf(TEXT("state %s"), *StateFilter);
					Session.Log(FString::Printf(TEXT("[OK] list(\"parameters\", %s) -> 0 (no parameters defined)"), *Location));
				}
				return Result;
			}

			// ---- list("bindings") ----
			if (FType.Equals(TEXT("bindings"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				const FStateTreeEditorPropertyBindings* Bindings = ED->GetPropertyEditorBindings();
				if (Bindings)
				{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
					// Build GUID → canonical selector map so list output is human-readable.
					TMap<FGuid, FString> GuidToSelector;
					EnumerateBindables(ED, [&GuidToSelector](const FResolvedBindable& R)
					{
						GuidToSelector.Add(R.ID, R.Selector);
					});
#endif
					TConstArrayView<FStateTreePropertyPathBinding> AllBindings = Bindings->GetBindings();
					int32 Idx = 1;
					for (const FStateTreePropertyPathBinding& B : AllBindings)
					{
						sol::table Entry = Lua.create_table();
						Entry["source"] = TCHAR_TO_UTF8(*B.GetSourcePath().ToString());
						Entry["target"] = TCHAR_TO_UTF8(*B.GetTargetPath().ToString());
						Entry["source_struct_id"] = TCHAR_TO_UTF8(*B.GetSourcePath().GetStructID().ToString());
						Entry["target_struct_id"] = TCHAR_TO_UTF8(*B.GetTargetPath().GetStructID().ToString());
						FConstStructView FunctionNodeView = B.GetPropertyFunctionNode();
						Entry["is_property_function"] = FunctionNodeView.IsValid();
						if (FunctionNodeView.IsValid())
						{
							if (const FStateTreeEditorNode* FunctionNode = FunctionNodeView.GetPtr<const FStateTreeEditorNode>())
							{
								const UScriptStruct* FunctionStruct = FunctionNode->Node.GetScriptStruct();
								Entry["function_type"] = FunctionStruct ? TCHAR_TO_UTF8(*FunctionStruct->GetName()) : "";
								Entry["function_id"] = TCHAR_TO_UTF8(*FunctionNode->ID.ToString());
								Entry["function_output"] = TCHAR_TO_UTF8(*B.GetSourcePath().ToString());
							}
						}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
						if (const FString* SrcSel = GuidToSelector.Find(B.GetSourcePath().GetStructID()))
							Entry["source_selector"] = TCHAR_TO_UTF8(**SrcSel);
						if (const FString* TgtSel = GuidToSelector.Find(B.GetTargetPath().GetStructID()))
							Entry["target_selector"] = TCHAR_TO_UTF8(**TgtSel);
#endif
						Result[Idx++] = Entry;
					}
					Session.Log(FString::Printf(TEXT("[OK] list(\"bindings\") -> %d property bindings"), AllBindings.Num()));
				}
				else
				{
					Session.Log(TEXT("[OK] list(\"bindings\") -> 0 (no bindings)"));
				}
				return Result;
			}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
			// ---- list("binding_sources") ----
			// Enumerates every bindable source/target the StateTree exposes, with its
			// canonical selector string. This is the discovery surface for
			// add("binding", { source = "...", target = "..." }).
			if (FType.Equals(TEXT("binding_sources"), ESearchCase::IgnoreCase))
			{
				sol::table Result = Lua.create_table();
				int32 Idx = 1;
				EnumerateBindables(ED, [&](const FResolvedBindable& R)
				{
					sol::table Entry = Lua.create_table();
					Entry["selector"] = TCHAR_TO_UTF8(*R.Selector);
					Entry["type"]     = TCHAR_TO_UTF8(*R.TypeTag);
					Entry["state"]    = TCHAR_TO_UTF8(*R.StateName);
					Entry["name"]     = TCHAR_TO_UTF8(*R.Name);
					Entry["index"]    = R.IndexInScope;
					Entry["struct"]   = TCHAR_TO_UTF8(*GetNameSafe(R.Struct));
					Entry["id"]       = TCHAR_TO_UTF8(*R.ID.ToString());
					Result[Idx++] = Entry;
				});
				Session.Log(FString::Printf(TEXT("[OK] list(\"binding_sources\") -> %d bindable nodes"), Idx - 1));
				return Result;
			}
#endif

			Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> unknown type. Valid: states, evaluators, global_tasks, parameters, linked_parameters, bindings, task_types, condition_types, evaluator_types, consideration_types, property_function_types, schemas, *_properties. With {state=\"..\"}: tasks, transitions, enter_conditions, considerations, parameters"), *FType));
			return sol::lua_nil;
		});

		// ---- set_properties({state=.., node_type=.., index=.., properties={...}}) ----
		AssetObj.set_function("set_properties", [ResolveST, &Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;

			std::string NodeType = Params.get_or<std::string>("node_type", "");
			int32 Index = Params.get_or("index", 0);
			std::string StateName = Params.get_or<std::string>("state", "");

			if (NodeType.empty()) { Session.Log(TEXT("[FAIL] set_properties() -> node_type required")); return sol::lua_nil; }

			sol::optional<sol::table> PropsOpt = Params.get<sol::optional<sol::table>>("properties");
			if (!PropsOpt.has_value()) { Session.Log(TEXT("[FAIL] set_properties() -> properties table required")); return sol::lua_nil; }
			sol::table Props = PropsOpt.value();

			FString FNodeType = NeoLuaStr::ToFString(NodeType);
			FString FStateName = NeoLuaStr::ToFString(StateName);

			// Locate the FStateTreeEditorNode
			FStateTreeEditorNode* EditorNode = nullptr;
			FString NodeLocation;

			if (FNodeType.Equals(TEXT("evaluator"), ESearchCase::IgnoreCase))
			{
				if (Index < 0 || Index >= ED->Evaluators.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> evaluator index %d out of range (%d)"), Index, ED->Evaluators.Num()));
					return sol::lua_nil;
				}
				EditorNode = &ED->Evaluators[Index];
				NodeLocation = FString::Printf(TEXT("evaluator[%d]"), Index);
			}
			else if (FNodeType.Equals(TEXT("property_function"), ESearchCase::IgnoreCase))
			{
				EditorNode = FindPropertyFunctionNodeInST(ED, Index);
				if (!EditorNode)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> property_function index %d not found"), Index));
					return sol::lua_nil;
				}
				NodeLocation = FString::Printf(TEXT("property_function[%d]"), Index);
			}
			else if (FNodeType.Equals(TEXT("global_task"), ESearchCase::IgnoreCase))
			{
				if (Index < 0 || Index >= ED->GlobalTasks.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> global_task index %d out of range (%d)"), Index, ED->GlobalTasks.Num()));
					return sol::lua_nil;
				}
				EditorNode = &ED->GlobalTasks[Index];
				NodeLocation = FString::Printf(TEXT("global_task[%d]"), Index);
			}
			else
			{
				if (FStateName.IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> '%s' requires a state name"), *FNodeType));
					return sol::lua_nil;
				}
				UStateTreeState* State = FindStateInEditor(ED, FStateName);
				if (!State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> state '%s' not found"), *FStateName));
					return sol::lua_nil;
				}

				if (FNodeType.Equals(TEXT("task"), ESearchCase::IgnoreCase))
				{
					EditorNode = FindStateTaskNode(ED, State, Index);
					if (!EditorNode)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> task index %d out of range (%d)"), Index, GetStateTaskCount(ED, State)));
						return sol::lua_nil;
					}
					NodeLocation = FString::Printf(TEXT("task[%d] in state %s"), Index, *FStateName);
				}
				else if (FNodeType.Equals(TEXT("condition"), ESearchCase::IgnoreCase))
				{
					if (Index < 0 || Index >= State->EnterConditions.Num())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> condition index %d out of range (%d)"), Index, State->EnterConditions.Num()));
						return sol::lua_nil;
					}
					EditorNode = &State->EnterConditions[Index];
					NodeLocation = FString::Printf(TEXT("condition[%d] in state %s"), Index, *FStateName);
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
				else if (FNodeType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase))
				{
					if (Index < 0 || Index >= State->Considerations.Num())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> consideration index %d out of range (%d)"), Index, State->Considerations.Num()));
						return sol::lua_nil;
					}
					EditorNode = &State->Considerations[Index];
					NodeLocation = FString::Printf(TEXT("consideration[%d] in state %s"), Index, *FStateName);
				}
#endif // ENGINE_MINOR_VERSION >= 5
				else
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> unknown node_type '%s'. Use: task, condition, evaluator, global_task, consideration, property_function"), *FNodeType));
					return sol::lua_nil;
				}
			}

			if (!EditorNode) { Session.Log(TEXT("[FAIL] set_properties() -> could not locate the requested node. Re-run list(\"tasks\"|\"enter_conditions\"|\"considerations\", {state=\"..\"}) and use a current index/id.")); return sol::lua_nil; }

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "SetSTProps", "Set StateTree Node Properties"));
			ED->Modify();

			int32 SetCount = 0;
			TArray<FString> PropResults;

			for (auto& [Key, Value] : Props)
			{
				if (!Key.is<std::string>()) continue;
				std::string KeyStr = Key.as<std::string>();
				FString PropName = NeoLuaStr::ToFString(KeyStr);

				// Convert sol value to string representation
				FString TextValue;
				if (Value.is<std::string>())
				{
					TextValue = NeoLuaStr::ToFString(Value.as<std::string>());
				}
				else if (Value.is<double>())
				{
					double NumValue = Value.as<double>();
					if (FMath::IsNearlyEqual(NumValue, FMath::RoundToDouble(NumValue)))
						TextValue = FString::Printf(TEXT("%d"), static_cast<int64>(NumValue));
					else
						TextValue = FString::SanitizeFloat(NumValue);
				}
				else if (Value.is<bool>())
				{
					TextValue = Value.as<bool>() ? TEXT("true") : TEXT("false");
				}
				else
				{
					PropResults.Add(FString::Printf(TEXT("  ! %s: unsupported value type"), *PropName));
					continue;
				}

				// Special handling for ExpressionOperand on the editor node itself
				if (PropName.Equals(TEXT("operand"), ESearchCase::IgnoreCase) ||
					PropName.Equals(TEXT("expression_operand"), ESearchCase::IgnoreCase) ||
					PropName.Equals(TEXT("ExpressionOperand"), ESearchCase::IgnoreCase))
				{
					EStateTreeExpressionOperand Op;
					if (ParseExpressionOperand(TextValue, Op))
					{
						EditorNode->ExpressionOperand = Op;
						PropResults.Add(FString::Printf(TEXT("  = ExpressionOperand -> %s"), *TextValue));
						SetCount++;
					}
					else
					{
						PropResults.Add(FString::Printf(TEXT("  ! ExpressionOperand: invalid value '%s' (use And, Or, Copy, Multiply)"), *TextValue));
					}
					continue;
				}

				// Expression indent for grouped utility/condition expressions
				if (PropName.Equals(TEXT("indent"), ESearchCase::IgnoreCase) ||
					PropName.Equals(TEXT("expression_indent"), ESearchCase::IgnoreCase) ||
					PropName.Equals(TEXT("ExpressionIndent"), ESearchCase::IgnoreCase))
				{
					int32 Indent = FCString::Atoi(*TextValue);
					Indent = FMath::Clamp(Indent, 0, (int32)UE::StateTree::MaxExpressionIndent);
					EditorNode->ExpressionIndent = static_cast<uint8>(Indent);
					PropResults.Add(FString::Printf(TEXT("  = ExpressionIndent -> %d"), Indent));
					SetCount++;
					continue;
				}

				// Try Node struct first, then Instance struct
				bool bSet = false;
				FString SetResult;

				if (EditorNode->Node.IsValid())
				{
					bSet = TrySetPropertyOnStructInstance(EditorNode->Node.GetScriptStruct(), EditorNode->Node.GetMutableMemory(), PropName, TextValue, SetResult);
				}

				if (!bSet && EditorNode->Instance.IsValid())
				{
					bSet = TrySetPropertyOnStructInstance(EditorNode->Instance.GetScriptStruct(), EditorNode->Instance.GetMutableMemory(), PropName, TextValue, SetResult);
				}

				// Try InstanceObject (UObject instance data)
				if (!bSet && EditorNode->InstanceObject)
				{
					FProperty* Property = NeoLuaProperty::FindPropertyByName(EditorNode->InstanceObject->GetClass(), PropName);
					if (Property)
					{
						void* ValuePtr = Property->ContainerPtrToValuePtr<void>(EditorNode->InstanceObject);
						if (ValuePtr)
						{
							NeoLuaProperty::FPropertyValueInput Input;
							Input.StringValue = TextValue;
							Input.bIsString = true;
							FString Error;
							if (NeoLuaProperty::SetPropertyValue(Property, ValuePtr, EditorNode->InstanceObject, Input, Error))
							{
								SetResult = FString::Printf(TEXT("  = %s -> %s"), *PropName, *TextValue);
							}
							else
							{
								SetResult = FString::Printf(TEXT("  ! %s: failed to set '%s'"), *PropName, *TextValue);
							}
						}
						bSet = true;
					}
				}

				if (bSet)
				{
					if (!SetResult.IsEmpty())
					{
						PropResults.Add(SetResult);
						if (SetResult.Contains(TEXT("  = "))) SetCount++;
					}
				}
				else
				{
					PropResults.Add(FString::Printf(TEXT("  ! %s: property not found on node or instance"), *PropName));
				}
			}

			if (SetCount > 0)
				StateTreeFinalize(ST);
			FString Output = FString::Printf(TEXT("Properties on %s: %d set"), *NodeLocation, SetCount);
			for (const FString& R : PropResults)
			{
				Output += TEXT("\n") + R;
			}
			if (SetCount > 0)
			{
				Session.Log(FString::Printf(TEXT("[OK] set_properties() -> %s"), *Output));
				return sol::make_object(Lua, true);
			}
			Session.Log(FString::Printf(TEXT("[FAIL] set_properties() -> %s"), *Output));
			return sol::make_object(Lua, false);
		});

		// ---- set_schema(class_name) ----
		AssetObj.set_function("set_schema", [ResolveST, &Session](sol::table /*self*/,
			const std::string& ClassName, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			FString FClassName = NeoLuaStr::ToFString(ClassName);

			UClass* SchemaClass = FindStateTreeSchemaClass(FClassName);

			if (!SchemaClass)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] set_schema(\"%s\") -> unknown schema class"), *FClassName));
				return sol::lua_nil;
			}

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "SetSTSchema", "Set StateTree Schema"));
			ED->Modify();

			UStateTreeSchema* NewSchema = NewObject<UStateTreeSchema>(ED, SchemaClass);
			ED->Schema = NewSchema;

			StateTreeFinalize(ST);
			Session.Log(FString::Printf(TEXT("[OK] set_schema(\"%s\")"), *SchemaClass->GetName()));
			return sol::make_object(Lua, true);
		});

		// ---- configure(type, params) ----
		AssetObj.set_function("configure", [ResolveST, &Session](sol::table /*self*/,
			const std::string& Type, sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			FString FType = NeoLuaStr::ToFString(Type);

			if (FType.Equals(TEXT("schema"), ESearchCase::IgnoreCase))
			{
				sol::object PropertiesObject = Params["properties"];
				if (!PropertiesObject.valid() || PropertiesObject.get_type() != sol::type::table)
				{
					Session.Log(TEXT("[FAIL] configure(\"schema\") -> properties table required"));
					return sol::make_object(Lua, false);
				}

				TArray<FStateTreeSchemaPropertyRequest> Requests;
				for (const auto& Pair : PropertiesObject.as<sol::table>())
				{
					if (!Pair.first.is<std::string>())
					{
						Session.Log(TEXT("[FAIL] configure(\"schema\") -> property names must be strings"));
						return sol::make_object(Lua, false);
					}

					FStateTreeSchemaPropertyRequest& Request = Requests.AddDefaulted_GetRef();
					Request.Name = NeoLuaStr::ToFString(Pair.first.as<std::string>());
					const sol::object& Value = Pair.second;
					if (Value.is<std::string>())
					{
						Request.Value.StringValue = NeoLuaStr::ToFString(Value.as<std::string>());
						Request.Value.bIsString = true;
					}
					else if (Value.is<bool>())
					{
						Request.Value.BoolValue = Value.as<bool>();
						Request.Value.bIsBool = true;
					}
					else if (Value.is<double>())
					{
						Request.Value.NumberValue = Value.as<double>();
						Request.Value.bIsNumber = true;
					}
					else
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] configure(\"schema\") -> unsupported value for property '%s'"),
							*Request.Name));
						return sol::make_object(Lua, false);
					}
				}

				FString ConfigureError;
				if (!ApplyStateTreeSchemaProperties(ST, ED->Schema, Requests, ConfigureError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"schema\") -> %s"),
						*ConfigureError));
					return sol::make_object(Lua, false);
				}

				Session.Log(FString::Printf(TEXT("[OK] configure(\"schema\") -> %d properties on %s"),
					Requests.Num(), *ED->Schema->GetClass()->GetName()));
				return sol::make_object(Lua, true);
			}

			if (FType.Equals(TEXT("state"), ESearchCase::IgnoreCase))
			{
				std::string StateName = Params.get_or<std::string>("name", "");
				if (StateName.empty()) { Session.Log(TEXT("[FAIL] configure(\"state\") -> name required")); return sol::lua_nil; }

				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FStateName);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> '%s' not found"), *FStateName)); return sol::lua_nil; }

				std::string SelStr = Params.get_or<std::string>("selection_behavior", "");
				EStateTreeStateSelectionBehavior RequestedSelectionBehavior = ParseSelBehavior(NeoLuaStr::ToFString(SelStr));
				FString SchemaError;
				if (!SelStr.empty() && !SchemaAllowsStateSelection(ED, RequestedSelectionBehavior, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> %s"), *SchemaError));
					return sol::make_object(Lua, false);
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				std::string TasksCompStr = Params.get_or<std::string>("tasks_completion", "");
				EStateTreeTaskCompletionType RequestedTasksCompletion = ParseTasksCompletion(NeoLuaStr::ToFString(TasksCompStr));
				if (!TasksCompStr.empty() && !SchemaAllowsTasksCompletion(ED, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> %s"), *SchemaError));
					return sol::make_object(Lua, false);
				}
#endif
				std::string LinkedAssetStr = Params.get_or<std::string>("linked_asset", "");
				if (!LinkedAssetStr.empty() && !SchemaAllowsStateType(ED, EStateTreeStateType::LinkedAsset, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> %s"), *SchemaError));
					return sol::make_object(Lua, false);
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				std::string LinkedSubtreeStr = Params.get_or<std::string>("linked_subtree", "");
				if (!LinkedSubtreeStr.empty() && !SchemaAllowsStateType(ED, EStateTreeStateType::Linked, SchemaError))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> %s"), *SchemaError));
					return sol::make_object(Lua, false);
				}
#endif

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTState", "Configure StateTree State"));
				ED->Modify();
				State->Modify();

				int32 SetCount = 0;
				TArray<FString> Results;

				sol::optional<bool> EnabledOpt = Params.get<sol::optional<bool>>("enabled");
				if (EnabledOpt.has_value())
				{
					State->bEnabled = EnabledOpt.value();
					Results.Add(FString::Printf(TEXT("  = enabled -> %s"), State->bEnabled ? TEXT("true") : TEXT("false")));
					SetCount++;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				std::string DescStr = Params.get_or<std::string>("description", "");
				if (!DescStr.empty())
				{
					State->Description = NeoLuaStr::ToFString(DescStr);
					Results.Add(FString::Printf(TEXT("  = description -> %s"), *State->Description));
					SetCount++;
				}
#endif

				if (!SelStr.empty())
				{
					State->SelectionBehavior = RequestedSelectionBehavior;
					Results.Add(FString::Printf(TEXT("  = selection_behavior -> %s"), *UEnum::GetValueAsString(State->SelectionBehavior)));
					SetCount++;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				if (!TasksCompStr.empty())
				{
					State->TasksCompletion = RequestedTasksCompletion;
					Results.Add(FString::Printf(TEXT("  = tasks_completion -> %s"), *UEnum::GetValueAsString(State->TasksCompletion)));
					SetCount++;
				}
#endif

				std::string TagStr = Params.get_or<std::string>("tag", "");
				if (!TagStr.empty())
				{
					FString FTag = NeoLuaStr::ToFString(TagStr);
					FGameplayTag ResolvedTag = FGameplayTag::RequestGameplayTag(::FName(*FTag), false);
					if (ResolvedTag.IsValid())
					{
						State->Tag = ResolvedTag;
						Results.Add(FString::Printf(TEXT("  = tag -> %s"), *State->Tag.ToString()));
						SetCount++;
					}
					else
					{
						Results.Add(FString::Printf(TEXT("  ! tag: gameplay tag '%s' is not registered"), *FTag));
					}
				}

				double WeightVal = Params.get_or("weight", -1.0);
				if (WeightVal >= 0.0)
				{
					State->Weight = static_cast<float>(WeightVal);
					Results.Add(FString::Printf(TEXT("  = weight -> %f"), State->Weight));
					SetCount++;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				double CustomTickVal = Params.get_or("custom_tick_rate", -1.0);
				if (CustomTickVal >= 0.0)
				{
					if (CustomTickVal > 0.0)
					{
						State->bHasCustomTickRate = true;
						State->CustomTickRate = static_cast<float>(CustomTickVal);
						Results.Add(FString::Printf(TEXT("  = custom_tick_rate -> %f"), State->CustomTickRate));
					}
					else
					{
						State->bHasCustomTickRate = false;
						State->CustomTickRate = 0.0f;
						Results.Add(TEXT("  = custom_tick_rate -> disabled"));
					}
					SetCount++;
				}
#endif

				if (!LinkedAssetStr.empty())
				{
					FString FLinkedAsset = NeoLuaStr::ToFString(LinkedAssetStr);
					UStateTree* LinkedAsset = NeoLuaAsset::Resolve<UStateTree>(FLinkedAsset);
					if (LinkedAsset)
					{
						State->Type = EStateTreeStateType::LinkedAsset;
						State->SetLinkedStateAsset(LinkedAsset);
						Results.Add(FString::Printf(TEXT("  = linked_asset -> %s"), *FLinkedAsset));
						SetCount++;
					}
					else
					{
						Results.Add(FString::Printf(TEXT("  ! linked_asset: '%s' not found"), *FLinkedAsset));
					}
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
				if (!LinkedSubtreeStr.empty())
				{
					FString FLinkedSubtree = NeoLuaStr::ToFString(LinkedSubtreeStr);
					UStateTreeState* LinkedState = FindStateInEditor(ED, FLinkedSubtree);
					if (LinkedState)
					{
						State->Type = EStateTreeStateType::Linked;
						State->SetLinkedState(LinkedState->GetLinkToState());
						Results.Add(FString::Printf(TEXT("  = linked_subtree -> %s"), *FLinkedSubtree));
						SetCount++;
					}
					else
					{
						Results.Add(FString::Printf(TEXT("  ! linked_subtree: state '%s' not found"), *FLinkedSubtree));
					}
				}
#endif

				sol::object LinkedParamsObj = Params.get<sol::object>("linked_parameters");
				if (LinkedParamsObj.valid() && LinkedParamsObj != sol::lua_nil)
				{
					if (!LinkedParamsObj.is<sol::table>())
					{
						Results.Add(TEXT("  ! linked_parameters: table required"));
					}
					else if (State->Type != EStateTreeStateType::Linked && State->Type != EStateTreeStateType::LinkedAsset)
					{
						Results.Add(TEXT("  ! linked_parameters: state is not linked"));
					}
					else if (!State->GetDefaultParameters())
					{
						Results.Add(TEXT("  ! linked_parameters: linked state has no default parameter bag"));
					}
					else
					{
						State->UpdateParametersFromLinkedSubtree();
						sol::table LinkedParams = LinkedParamsObj.as<sol::table>();
						for (auto& [Key, Value] : LinkedParams)
						{
							if (!Key.is<std::string>())
							{
								continue;
							}

							FString ParamName = NeoLuaStr::ToFString(Key.as<std::string>());
							FString OverrideResult;
							if (!SetLinkedParameterOverride(State, ParamName, Value, true, OverrideResult))
							{
								Results.Add(FString::Printf(TEXT("  ! linked_parameters.%s: %s"), *ParamName, *OverrideResult));
								continue;
							}

							Results.Add(FString::Printf(TEXT("  = linked_parameters.%s -> override"), *ParamName));
							SetCount++;
						}
					}
				}

				sol::object ClearLinkedParamsObj = Params.get<sol::object>("clear_linked_parameters");
				if (ClearLinkedParamsObj.valid() && ClearLinkedParamsObj != sol::lua_nil)
				{
					if (State->Type != EStateTreeStateType::Linked && State->Type != EStateTreeStateType::LinkedAsset)
					{
						Results.Add(TEXT("  ! clear_linked_parameters: state is not linked"));
					}
					else
					{
						State->UpdateParametersFromLinkedSubtree();
						auto ClearOne = [&](const FString& ParamName)
						{
							FString OverrideResult;
							if (!SetLinkedParameterOverride(State, ParamName, sol::object(), false, OverrideResult))
							{
								Results.Add(FString::Printf(TEXT("  ! clear_linked_parameters.%s: %s"), *ParamName, *OverrideResult));
								return;
							}

							Results.Add(FString::Printf(TEXT("  = clear_linked_parameters.%s"), *ParamName));
							SetCount++;
						};

						if (ClearLinkedParamsObj.is<std::string>())
						{
							ClearOne(NeoLuaStr::ToFString(ClearLinkedParamsObj.as<std::string>()));
						}
						else if (ClearLinkedParamsObj.is<sol::table>())
						{
							sol::table ClearTable = ClearLinkedParamsObj.as<sol::table>();
							for (auto& [Key, Value] : ClearTable)
							{
								if (Value.is<std::string>())
								{
									ClearOne(NeoLuaStr::ToFString(Value.as<std::string>()));
								}
								else if (Key.is<std::string>())
								{
									ClearOne(NeoLuaStr::ToFString(Key.as<std::string>()));
								}
							}
						}
						else
						{
							Results.Add(TEXT("  ! clear_linked_parameters: string or table required"));
						}
					}
				}

				// Rename state
				std::string RenameStr = Params.get_or<std::string>("rename", "");
				if (!RenameStr.empty())
				{
					FString FNewName = NeoLuaStr::ToFString(RenameStr);
					State->Name = ::FName(*FNewName);
					Results.Add(FString::Printf(TEXT("  = name -> %s"), *FNewName));
					SetCount++;
				}

				// Required event to enter — accepts a tag string, "none"/"clear" to reset,
				// or a table {tag=.., payload_struct=.., consume_on_select=..}.
				sol::object ReqEventObj = Params.get<sol::object>("required_event");
				if (ReqEventObj.valid() && ReqEventObj != sol::lua_nil)
				{
					if (ReqEventObj.is<std::string>())
					{
						FString FReqEvent = NeoLuaStr::ToFString(ReqEventObj.as<std::string>());
						if (FReqEvent.Equals(TEXT("none"), ESearchCase::IgnoreCase) || FReqEvent.Equals(TEXT("clear"), ESearchCase::IgnoreCase) || FReqEvent.IsEmpty())
						{
							State->bHasRequiredEventToEnter = false;
							State->RequiredEventToEnter = FStateTreeEventDesc();
							Results.Add(TEXT("  = required_event -> cleared"));
							SetCount++;
						}
						else
						{
							FString DescErr;
							FStateTreeEventDesc NewDesc;
							if (ApplyEventDescFromLua(NewDesc, ReqEventObj, DescErr))
							{
								State->bHasRequiredEventToEnter = NewDesc.IsValid();
								State->RequiredEventToEnter = NewDesc;
								Results.Add(FString::Printf(TEXT("  = required_event -> %s"), *State->RequiredEventToEnter.Tag.ToString()));
								SetCount++;
							}
							else
							{
								Results.Add(FString::Printf(TEXT("  ! required_event: %s"), *DescErr));
							}
						}
					}
					else
					{
						FString DescErr;
						if (ApplyEventDescFromLua(State->RequiredEventToEnter, ReqEventObj, DescErr))
						{
							State->bHasRequiredEventToEnter = State->RequiredEventToEnter.IsValid();
							Results.Add(FString::Printf(TEXT("  = required_event -> tag=%s, payload=%s, consume=%s"),
								*State->RequiredEventToEnter.Tag.ToString(),
								State->RequiredEventToEnter.PayloadStruct ? *State->RequiredEventToEnter.PayloadStruct->GetName() : TEXT("none"),
								State->RequiredEventToEnter.bConsumeEventOnSelect ? TEXT("true") : TEXT("false")));
							SetCount++;
						}
						else
						{
							Results.Add(FString::Printf(TEXT("  ! required_event: %s"), *DescErr));
						}
					}
				}

				// Check prerequisites when activating child directly
				sol::optional<bool> CheckPrereqOpt = Params.get<sol::optional<bool>>("check_prerequisites_for_child");
				if (CheckPrereqOpt.has_value())
				{
					State->bCheckPrerequisitesWhenActivatingChildDirectly = CheckPrereqOpt.value();
					Results.Add(FString::Printf(TEXT("  = check_prerequisites_for_child -> %s"),
						State->bCheckPrerequisitesWhenActivatingChildDirectly ? TEXT("true") : TEXT("false")));
					SetCount++;
				}

				if (SetCount > 0)
				{
					StateTreeFinalize(ST);
				}
				FString Output = FString::Printf(TEXT("State '%s': %d properties set"), *FStateName, SetCount);
				for (const FString& R : Results) Output += TEXT("\n") + R;
				if (SetCount > 0)
				{
					Session.Log(FString::Printf(TEXT("[OK] configure(\"state\") -> %s"), *Output));
					return sol::make_object(Lua, true);
				}
				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"state\") -> %s"), *Output));
				return sol::make_object(Lua, false);
			}
			else if (FType.Equals(TEXT("parameter"), ESearchCase::IgnoreCase))
			{
				std::string ParamName = Params.get_or<std::string>("name", "");
				std::string StateName = Params.get_or<std::string>("state", "");
				if (ParamName.empty())
				{
					Session.Log(TEXT("[FAIL] configure(\"parameter\") -> name required"));
					return sol::lua_nil;
				}

				FString FParamName = NeoLuaStr::ToFString(ParamName);
				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FStateName.IsEmpty() ? nullptr : FindStateInEditor(ED, FStateName);
				if (!FStateName.IsEmpty() && !State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> state '%s' not found"), *FStateName));
					return sol::lua_nil;
				}

				FString BagError;
				FInstancedPropertyBag* Bag = GetParameterBag(ED, FStateName, BagError);
				if (!Bag)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> %s"), *BagError));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTParam", "Configure StateTree Parameter"));
				ED->Modify();
				if (State)
				{
					State->Modify();
				}

				int32 SetCount = 0;
				TArray<FString> Results;
				FString CurrentName = FParamName;

				std::string RenameStr = Params.get_or<std::string>("rename", "");
				if (!RenameStr.empty())
				{
					FString FNewName = NeoLuaStr::ToFString(RenameStr);
					FString RenameError;
					if (!TryRenameStateTreeParameter(Bag, FName(*CurrentName), FName(*FNewName), RenameError))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> rename '%s' to '%s' failed: %s"), *CurrentName, *FNewName, *RenameError));
						return sol::make_object(Lua, false);
					}
					Results.Add(FString::Printf(TEXT("  = rename %s -> %s"), *CurrentName, *FNewName));
					CurrentName = FNewName;
					SetCount++;
				}

				sol::object ValueObj = Params.get<sol::object>("value");
				if (!ValueObj.valid() || ValueObj == sol::lua_nil)
				{
					ValueObj = Params.get<sol::object>("default_value");
				}
				if (ValueObj.valid() && ValueObj != sol::lua_nil)
				{
					FString SetError;
					if (!NeoLuaProperty::SetPropertyBagValue(*Bag, FName(*CurrentName), ValueObj, SetError))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> value for '%s' failed: %s"), *CurrentName, *SetError));
						return sol::make_object(Lua, false);
					}
					Results.Add(FString::Printf(TEXT("  = value -> %s"), *CurrentName));
					SetCount++;
				}

				if (SetCount > 0)
				{
					NotifyStateTreeParametersChanged(ST, ED, State);
					StateTreeFinalize(ST);
				}

				FString Location = FStateName.IsEmpty() ? TEXT("global") : FString::Printf(TEXT("state %s"), *FStateName);
				FString Output = FString::Printf(TEXT("Parameter '%s' (%s): %d changes"), *FParamName, *Location, SetCount);
				for (const FString& R : Results) Output += TEXT("\n") + R;
				if (SetCount > 0)
				{
					Session.Log(FString::Printf(TEXT("[OK] configure(\"parameter\") -> %s"), *Output));
					return sol::make_object(Lua, true);
				}

				Session.Log(FString::Printf(TEXT("[FAIL] configure(\"parameter\") -> %s"), *Output));
				return sol::make_object(Lua, false);
			}
			else if (FType.Equals(TEXT("linked_parameter"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("linked_parameter_override"), ESearchCase::IgnoreCase))
			{
				std::string StateName = Params.get_or<std::string>("state", "");
				std::string ParamName = Params.get_or<std::string>("name", "");
				if (StateName.empty() || ParamName.empty())
				{
					Session.Log(TEXT("[FAIL] configure(\"linked_parameter\") -> state and name required"));
					return sol::lua_nil;
				}

				FString FStateName = NeoLuaStr::ToFString(StateName);
				FString FParamName = NeoLuaStr::ToFString(ParamName);
				UStateTreeState* State = FindStateInEditor(ED, FStateName);
				if (!State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"linked_parameter\") -> state '%s' not found"), *FStateName));
					return sol::lua_nil;
				}

				const bool bOverride = Params.get_or("overridden", Params.get_or("override", true));
				sol::object Value = Params.get<sol::object>("value");

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTLinkedParam", "Configure StateTree Linked Parameter"));
				ED->Modify();
				State->Modify();

				FString ResultText;
				if (!SetLinkedParameterOverride(State, FParamName, Value, bOverride, ResultText))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"linked_parameter\") -> %s"), *ResultText));
					return sol::make_object(Lua, false);
				}

				StateTreeFinalize(ST);
				Session.Log(FString::Printf(TEXT("[OK] configure(\"linked_parameter\", state=\"%s\", name=\"%s\") -> %s"), *FStateName, *FParamName, *ResultText));
				return sol::make_object(Lua, true);
			}
			else if (FType.Equals(TEXT("transition"), ESearchCase::IgnoreCase))
			{
				std::string StateName = Params.get_or<std::string>("state", "");
				int32 TransIdx = Params.get_or("index", -1);
				if (StateName.empty() || TransIdx < 0) { Session.Log(TEXT("[FAIL] configure(\"transition\") -> state and index required")); return sol::lua_nil; }

				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FStateName);
				if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> state '%s' not found"), *FStateName)); return sol::lua_nil; }

				if (TransIdx >= State->Transitions.Num())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> index %d out of range (%d)"), TransIdx, State->Transitions.Num()));
					return sol::lua_nil;
				}

				FStateTreeTransition& Trans = State->Transitions[TransIdx];

				int32 SetCount = 0;
				TArray<FString> Results;

				sol::optional<bool> EnabledOpt = Params.get<sol::optional<bool>>("transition_enabled");
				double DelayVariance = Params.get_or("delay_random_variance", -1.0);
				double DelayVal = Params.get_or("delay", -1.0);
				std::string PriorityStr = Params.get_or<std::string>("priority", "");
				std::string TriggerStr = Params.get_or<std::string>("trigger", "");
				std::string TargetStr = Params.get_or<std::string>("target", "");
				sol::object EventTagObj = Params.get<sol::object>("event_tag");
				if (!EventTagObj.valid() || EventTagObj == sol::lua_nil)
				{
					EventTagObj = Params.get<sol::object>("required_event");
				}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				sol::object DelegateBindingObj = Params.get<sol::object>("delegate_binding");
#endif

				const bool bHasTargetRequest = !TargetStr.empty();
				const bool bHasEventRequest = EventTagObj.valid() && EventTagObj != sol::lua_nil;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				const bool bHasDelegateBindingRequest = DelegateBindingObj.valid() && DelegateBindingObj != sol::lua_nil;
#else
				const bool bHasDelegateBindingRequest = false;
#endif
				const bool bHasSupportedEdit =
					EnabledOpt.has_value() ||
					DelayVariance >= 0.0 ||
					DelayVal >= 0.0 ||
					!PriorityStr.empty() ||
					!TriggerStr.empty() ||
					bHasTargetRequest ||
					bHasEventRequest ||
					bHasDelegateBindingRequest;

				if (!bHasSupportedEdit)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': no supported transition edits requested"), TransIdx, *FStateName));
					return sol::make_object(Lua, false);
				}

				FString FTarget;
				EStateTreeTransitionType TargetTransType = EStateTreeTransitionType::None;
				UStateTreeState* TargetState = nullptr;
				if (bHasTargetRequest)
				{
					FTarget = NeoLuaStr::ToFString(TargetStr);
					TargetTransType = ParseTransType(FTarget);
					if (TargetTransType == EStateTreeTransitionType::GotoState)
					{
						TargetState = FindStateInEditor(ED, FTarget);
						if (!TargetState)
						{
							Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': target state '%s' not found"), TransIdx, *FStateName, *FTarget));
							return sol::make_object(Lua, false);
						}
					}
				}

				FStateTreeEventDesc NewRequiredEvent = Trans.RequiredEvent;
				if (bHasEventRequest)
				{
					FString DescErr;
					if (!ApplyEventDescFromLua(NewRequiredEvent, EventTagObj, DescErr))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': event_tag: %s"), TransIdx, *FStateName, *DescErr));
						return sol::make_object(Lua, false);
					}
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				bool bApplyDelegateBinding = false;
				FString DelegateSrcNodeType;
				FString DelegateSrcProp;
				FPropertyBindingPath DelegateSourcePath;
				FPropertyBindingPath DelegateTargetPath;
				if (bHasDelegateBindingRequest)
				{
					if (!DelegateBindingObj.is<sol::table>())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': delegate_binding table required"), TransIdx, *FStateName));
						return sol::make_object(Lua, false);
					}

					sol::table D = DelegateBindingObj.as<sol::table>();
					FString SrcState = NeoLuaStr::ToFString(D.get_or<std::string>("source_state", ""));
					DelegateSrcNodeType = NeoLuaStr::ToFString(D.get_or<std::string>("source_node_type", ""));
					const int32 SrcIdx = D.get_or("source_index", 0);
					DelegateSrcProp = NeoLuaStr::ToFString(D.get_or<std::string>("source_property", ""));
					if (DelegateSrcNodeType.IsEmpty() || DelegateSrcProp.IsEmpty())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': delegate_binding requires source_node_type and source_property"), TransIdx, *FStateName));
						return sol::make_object(Lua, false);
					}

					FStateTreeEditorNode* SourceNode = FindEditorNodeInST(ED, SrcState, DelegateSrcNodeType, SrcIdx);
					if (!SourceNode)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': delegate_binding source node not found (%s %s[%d])"), TransIdx, *FStateName, *SrcState, *DelegateSrcNodeType, SrcIdx));
						return sol::make_object(Lua, false);
					}

					DelegateSourcePath = FPropertyBindingPath(SourceNode->ID);
					DelegateTargetPath = FPropertyBindingPath(Trans.ID, GET_MEMBER_NAME_CHECKED(FStateTreeTransition, DelegateListener));
					if (!DelegateSourcePath.FromString(DelegateSrcProp))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> Transition[%d] in '%s': delegate_binding invalid source property path '%s'"), TransIdx, *FStateName, *DelegateSrcProp));
						return sol::make_object(Lua, false);
					}

					bApplyDelegateBinding = true;
				}
#endif

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTTrans", "Configure StateTree Transition"));
				ED->Modify();
				State->Modify();

				if (EnabledOpt.has_value())
				{
					Trans.bTransitionEnabled = EnabledOpt.value();
					Results.Add(FString::Printf(TEXT("  = transition_enabled -> %s"), Trans.bTransitionEnabled ? TEXT("true") : TEXT("false")));
					SetCount++;
				}

				if (DelayVariance >= 0.0)
				{
					Trans.DelayRandomVariance = static_cast<float>(DelayVariance);
					Results.Add(FString::Printf(TEXT("  = delay_random_variance -> %f"), Trans.DelayRandomVariance));
					SetCount++;
				}

				if (DelayVal >= 0.0)
				{
					if (DelayVal > 0.0)
					{
						Trans.bDelayTransition = true;
						Trans.DelayDuration = static_cast<float>(DelayVal);
						Results.Add(FString::Printf(TEXT("  = delay -> %f"), Trans.DelayDuration));
					}
					else
					{
						Trans.bDelayTransition = false;
						Trans.DelayDuration = 0.0f;
						Results.Add(TEXT("  = delay -> disabled"));
					}
					SetCount++;
				}

				if (!PriorityStr.empty())
				{
					Trans.Priority = ParsePriority(NeoLuaStr::ToFString(PriorityStr));
					Results.Add(FString::Printf(TEXT("  = priority -> %s"), *UEnum::GetValueAsString(Trans.Priority)));
					SetCount++;
				}

				// Change trigger
				if (!TriggerStr.empty())
				{
					Trans.Trigger = ParseTrigger(NeoLuaStr::ToFString(TriggerStr));
					Results.Add(FString::Printf(TEXT("  = trigger -> %s"), *UEnum::GetValueAsString(Trans.Trigger)));
					SetCount++;
				}

				// Change target
				if (bHasTargetRequest)
				{
					Trans.State.LinkType = TargetTransType;
					if (TargetTransType == EStateTreeTransitionType::GotoState)
					{
						Trans.State.ID = TargetState->ID;
						Trans.State.Name = TargetState->Name;
						Results.Add(FString::Printf(TEXT("  = target -> %s"), *FTarget));
						SetCount++;
					}
					else
					{
						Trans.State.ID = FGuid();
						Trans.State.Name = NAME_None;
						Results.Add(FString::Printf(TEXT("  = target -> %s"), *UEnum::GetValueAsString(TargetTransType)));
						SetCount++;
					}
				}

				// Change event tag — accepts a tag string or a table {tag=.., payload_struct=.., consume_on_select=..}
				if (bHasEventRequest)
				{
					Trans.RequiredEvent = NewRequiredEvent;
					Results.Add(FString::Printf(TEXT("  = event_tag -> tag=%s, payload=%s, consume=%s"),
						*Trans.RequiredEvent.Tag.ToString(),
						Trans.RequiredEvent.PayloadStruct ? *Trans.RequiredEvent.PayloadStruct->GetName() : TEXT("none"),
						Trans.RequiredEvent.bConsumeEventOnSelect ? TEXT("true") : TEXT("false")));
					SetCount++;
				}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
				// Delegate listener binding for OnDelegate trigger
				if (bApplyDelegateBinding)
				{
					ED->AddPropertyBinding(DelegateSourcePath, DelegateTargetPath);
					Results.Add(FString::Printf(TEXT("  = delegate_binding -> %s.%s -> DelegateListener"),
						*DelegateSrcNodeType, *DelegateSrcProp));
					SetCount++;
				}
#endif

				if (SetCount == 0)
				{
					FString Output = FString::Printf(TEXT("Transition[%d] in '%s': no transition properties set"), TransIdx, *FStateName);
					for (const FString& R : Results) Output += TEXT("\n") + R;
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"transition\") -> %s"), *Output));
					return sol::make_object(Lua, false);
				}

				StateTreeFinalize(ST);
				FString Output = FString::Printf(TEXT("Transition[%d] in '%s': %d properties set"), TransIdx, *FStateName, SetCount);
				for (const FString& R : Results) Output += TEXT("\n") + R;
				Session.Log(FString::Printf(TEXT("[OK] configure(\"transition\") -> %s"), *Output));
				return sol::make_object(Lua, true);
			}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
			else if (FType.Equals(TEXT("global_tasks_completion"), ESearchCase::IgnoreCase))
			{
				std::string CompStr = Params.get_or<std::string>("value", "");
				if (CompStr.empty()) CompStr = Params.get_or<std::string>("completion", "");
				if (CompStr.empty()) { Session.Log(TEXT("[FAIL] configure(\"global_tasks_completion\") -> value required (Any or All)")); return sol::lua_nil; }

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTGTC", "Configure StateTree Global Tasks Completion"));
				ED->Modify();
				ED->GlobalTasksCompletion = ParseTasksCompletion(NeoLuaStr::ToFString(CompStr));
				StateTreeFinalize(ST);

				Session.Log(FString::Printf(TEXT("[OK] configure(\"global_tasks_completion\") -> %s"), *UEnum::GetValueAsString(ED->GlobalTasksCompletion)));
				return sol::make_object(Lua, true);
			}
#endif

			// ---- configure("task") / configure("condition") / configure("consideration") ----
			// Delegates to the same property-setting logic as set_properties()
			if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("condition"), ESearchCase::IgnoreCase) ||
				FType.Equals(TEXT("consideration"), ESearchCase::IgnoreCase))
			{
				std::string StateName = Params.get_or<std::string>("state", "");
				int32 Index = Params.get_or("index", 0);
				if (StateName.empty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> state required"), *FType));
					return sol::lua_nil;
				}

				FString FStateName = NeoLuaStr::ToFString(StateName);
				UStateTreeState* State = FindStateInEditor(ED, FStateName);
				if (!State)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> state '%s' not found"), *FType, *FStateName));
					return sol::lua_nil;
				}

				TArray<FStateTreeEditorNode>* Arr = nullptr;
				FStateTreeEditorNode* EditorNode = nullptr;
				if (FType.Equals(TEXT("task"), ESearchCase::IgnoreCase))
				{
					EditorNode = FindStateTaskNode(ED, State, Index);
				}
				else if (FType.Equals(TEXT("condition"), ESearchCase::IgnoreCase)) Arr = &State->EnterConditions;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
				else Arr = &State->Considerations;
#endif // ENGINE_MINOR_VERSION >= 5

				if (Arr)
				{
					if (Index < 0 || Index >= Arr->Num())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> index %d out of range (%d)"), *FType, Index, Arr->Num()));
						return sol::lua_nil;
					}
					EditorNode = &(*Arr)[Index];
				}

				if (!EditorNode)
				{
					const int32 Count = FType.Equals(TEXT("task"), ESearchCase::IgnoreCase) ? GetStateTaskCount(ED, State) : 0;
					Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> index %d out of range (%d)"), *FType, Index, Count));
					return sol::lua_nil;
				}

				const FScopedTransaction Tx(NSLOCTEXT("AIK", "ConfigSTNode", "Configure StateTree Node"));
				ED->Modify();
				State->Modify();

				int32 SetCount = 0;
				TArray<FString> PropResults;

				for (auto& [Key, Value] : Params)
				{
					if (!Key.is<std::string>()) continue;
					std::string KeyStr = Key.as<std::string>();
					// Skip control params
					if (KeyStr == "state" || KeyStr == "index") continue;

					FString PropName = NeoLuaStr::ToFString(KeyStr);
					FString TextValue;
					if (Value.is<std::string>()) TextValue = NeoLuaStr::ToFString(Value.as<std::string>());
					else if (Value.is<bool>()) TextValue = Value.as<bool>() ? TEXT("true") : TEXT("false");
					else if (Value.is<double>())
					{
						double D = Value.as<double>();
						if (FMath::IsNearlyEqual(D, FMath::RoundToDouble(D)))
							TextValue = FString::Printf(TEXT("%d"), static_cast<int64>(D));
						else
							TextValue = FString::SanitizeFloat(D);
					}
					else continue;

					// Handle ExpressionOperand specially
					if (PropName.Equals(TEXT("operand"), ESearchCase::IgnoreCase) ||
						PropName.Equals(TEXT("ExpressionOperand"), ESearchCase::IgnoreCase))
					{
						EStateTreeExpressionOperand Op;
						if (ParseExpressionOperand(TextValue, Op))
						{
							EditorNode->ExpressionOperand = Op;
							PropResults.Add(FString::Printf(TEXT("  = ExpressionOperand -> %s"), *TextValue));
							SetCount++;
						}
						else
						{
							PropResults.Add(FString::Printf(TEXT("  ! ExpressionOperand: invalid value '%s' (use And, Or, Copy, Multiply)"), *TextValue));
						}
						continue;
					}

					// Handle ExpressionIndent
					if (PropName.Equals(TEXT("indent"), ESearchCase::IgnoreCase) ||
						PropName.Equals(TEXT("expression_indent"), ESearchCase::IgnoreCase) ||
						PropName.Equals(TEXT("ExpressionIndent"), ESearchCase::IgnoreCase))
					{
						int32 Indent = FCString::Atoi(*TextValue);
						Indent = FMath::Clamp(Indent, 0, (int32)UE::StateTree::MaxExpressionIndent);
						EditorNode->ExpressionIndent = static_cast<uint8>(Indent);
						PropResults.Add(FString::Printf(TEXT("  = ExpressionIndent -> %d"), Indent));
						SetCount++;
						continue;
					}

					bool bSet = false;
					FString SetResult;
					if (EditorNode->Node.IsValid())
						bSet = TrySetPropertyOnStructInstance(EditorNode->Node.GetScriptStruct(), EditorNode->Node.GetMutableMemory(), PropName, TextValue, SetResult);
					if (!bSet && EditorNode->Instance.IsValid())
						bSet = TrySetPropertyOnStructInstance(EditorNode->Instance.GetScriptStruct(), EditorNode->Instance.GetMutableMemory(), PropName, TextValue, SetResult);
					if (!bSet && EditorNode->InstanceObject)
					{
						FProperty* Property = NeoLuaProperty::FindPropertyByName(EditorNode->InstanceObject->GetClass(), PropName);
						if (Property)
						{
							void* ValuePtr = Property->ContainerPtrToValuePtr<void>(EditorNode->InstanceObject);
							NeoLuaProperty::FPropertyValueInput Input;
							Input.StringValue = TextValue;
							Input.bIsString = true;
							FString Error;
							if (ValuePtr && NeoLuaProperty::SetPropertyValue(Property, ValuePtr, EditorNode->InstanceObject, Input, Error))
								SetResult = FString::Printf(TEXT("  = %s -> %s"), *PropName, *TextValue);
							else
								SetResult = FString::Printf(TEXT("  ! %s: failed to set '%s'"), *PropName, *TextValue);
							bSet = true;
						}
					}

					if (bSet)
					{
						if (!SetResult.IsEmpty())
						{
							PropResults.Add(SetResult);
							if (SetResult.Contains(TEXT("  = "))) SetCount++;
						}
					}
					else
					{
						PropResults.Add(FString::Printf(TEXT("  ! %s: property not found"), *PropName));
					}
				}

				StateTreeFinalize(ST);
				FString Output = FString::Join(PropResults, TEXT("\n"));
				Session.Log(FString::Printf(TEXT("[OK] configure(\"%s\", state=\"%s\", index=%d) -> %d properties set\n%s"),
					*FType, *FStateName, Index, SetCount, *Output));
				return sol::make_object(Lua, SetCount > 0);
			}

			Session.Log(FString::Printf(TEXT("[FAIL] configure(\"%s\") -> unknown type. Valid: state, parameter, linked_parameter, transition, task, condition, consideration, global_tasks_completion"), *FType));
			return sol::lua_nil;
		});

		// ---- move_state({name=.., parent=.., index=..}) ----
		AssetObj.set_function("move_state", [ResolveST, &Session](sol::table /*self*/,
			sol::table Params, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			std::string NameStr = Params.get_or<std::string>("name", "");
			if (NameStr.empty()) { Session.Log(TEXT("[FAIL] move_state() -> name required")); return sol::lua_nil; }

			FString FNameStr = NeoLuaStr::ToFString(NameStr);
			UStateTreeState* State = FindStateInEditor(ED, FNameStr);
			if (!State) { Session.Log(FString::Printf(TEXT("[FAIL] move_state() -> state '%s' not found"), *FNameStr)); return sol::lua_nil; }

			std::string ParentStr = Params.get_or<std::string>("parent", "");
			int32 InsertIdx = Params.get_or("index", -1);

			const FScopedTransaction Tx(NSLOCTEXT("AIK", "MoveSTState", "Move StateTree State"));
			ED->Modify();

			// Remove from current location
			if (State->Parent)
			{
				State->Parent->Modify();
				State->Parent->Children.Remove(State);
			}
			else
			{
				ED->SubTrees.Remove(State);
			}

			FString FParent = NeoLuaStr::ToFString(ParentStr);
			if (!FParent.IsEmpty())
			{
				UStateTreeState* NewParent = FindStateInEditor(ED, FParent);
				if (!NewParent)
				{
					// Restore to root if new parent not found
					ED->SubTrees.Add(State);
					State->Parent = nullptr;
					Session.Log(FString::Printf(TEXT("[FAIL] move_state() -> new parent '%s' not found, state restored to root"), *FParent));
					return sol::lua_nil;
				}
				NewParent->Modify();
				State->Parent = NewParent;
				if (InsertIdx >= 0 && InsertIdx < NewParent->Children.Num())
					NewParent->Children.Insert(State, InsertIdx);
				else
					NewParent->Children.Add(State);
			}
			else
			{
				// Move to root level
				State->Parent = nullptr;
				if (InsertIdx >= 0 && InsertIdx < ED->SubTrees.Num())
					ED->SubTrees.Insert(State, InsertIdx);
				else
					ED->SubTrees.Add(State);
			}

			StateTreeFinalize(ST);
			FString Location = FParent.IsEmpty() ? TEXT("root") : FString::Printf(TEXT("under '%s'"), *FParent);
			Session.Log(FString::Printf(TEXT("[OK] move_state(\"%s\") -> moved %s%s"),
				*FNameStr, *Location,
				InsertIdx >= 0 ? *FString::Printf(TEXT(" at index %d"), InsertIdx) : TEXT("")));
			return sol::make_object(Lua, true);
		});

		// ---- compile() ----
		AssetObj.set_function("compile", [ResolveST, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			ST->Modify();
			ED->Modify();

			// Run engine's safety net first — validation fixes up bindings, linked states,
			// editor schema, and transactional flags so the compile sees a consistent tree.
			StateTreeFinalize(ST);

			FString Msg;
			bool bOK = CompileST(ST, Msg);

			sol::table Result = Lua.create_table();
			Result["success"] = bOK;
			Result["message"] = TCHAR_TO_UTF8(*Msg);

			Session.Log(FString::Printf(TEXT("[%s] compile() -> %s"), bOK ? TEXT("OK") : TEXT("FAIL"), *Msg));
			return Result;
		});

		// ---- info() ----
		AssetObj.set_function("info", [ResolveST, &Session](sol::table /*self*/, sol::this_state S) -> sol::object
		{
			sol::state_view Lua(S);
			UStateTree* ST = nullptr; UStateTreeEditorData* ED = nullptr;
			if (!ResolveST(ST, ED)) return sol::lua_nil;
			sol::table Result = Lua.create_table();

			// Count states
			int32 TotalStates = 0;
			int32 TotalTasks = 0;
			int32 TotalTransitions = 0;
			auto CountRecursive = [&](auto& Self, UStateTreeState* State) -> void
			{
				if (!State) return;
				TotalStates++;
				TotalTasks += GetStateTaskCount(ED, State);
				TotalTransitions += State->Transitions.Num();
				for (UStateTreeState* Child : State->Children)
					Self(Self, Child);
			};
			for (UStateTreeState* Sub : ED->SubTrees)
				CountRecursive(CountRecursive, Sub);

			Result["states"] = TotalStates;
			Result["tasks"] = TotalTasks;
			Result["transitions"] = TotalTransitions;
			Result["evaluators"] = ED->Evaluators.Num();
			Result["global_tasks"] = ED->GlobalTasks.Num();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
			Result["global_tasks_completion"] = TCHAR_TO_UTF8(*UEnum::GetValueAsString(ED->GlobalTasksCompletion));
#endif
			Result["subtrees"] = ED->SubTrees.Num();

			if (ED->Schema)
				Result["schema"] = TCHAR_TO_UTF8(*ED->Schema->GetClass()->GetName());

			Session.Log(FString::Printf(TEXT("[OK] info() -> %d states, %d tasks, %d transitions, %d evaluators"),
				TotalStates, TotalTasks, TotalTransitions, ED->Evaluators.Num()));
			return Result;
		});
	});
}

#else // ENGINE_MINOR_VERSION < 5

static TArray<FLuaFunctionDoc> StateTreeDocs = {};

#endif // ENGINE_MINOR_VERSION >= 5

static void StateTree_TryBind(sol::state& Lua, FLuaSessionData& Session)
{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
	BindStateTree(Lua, Session);
#else
	Session.Log(TEXT("[WARN] StateTree editing requires UE 5.5+. Binding not available in this engine version."));
#endif
}

namespace NSAIStateTreeExtension
{
	const TArray<FLuaFunctionDoc>& GetStateTreeLuaDocs()
	{
		return StateTreeDocs;
	}

	void BindStateTreeLua(sol::state& Lua, FLuaSessionData& Session)
	{
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("StateTreeModule")))
		{
			Session.Log(TEXT("[WARN] StateTree plugin is not loaded. Enable it in Edit > Plugins to use this feature."));
			return;
		}
		StateTree_TryBind(Lua, Session);
#if WITH_DEV_AUTOMATION_TESTS
		// Dev-only failure injection hook for the automation suite.
		Lua.set_function("__nsai_statetree_inject_failure", [](int32 Stage)
		{
			GStateTreeSchemaApplyFailureStage = Stage;
			return true;
		});
#endif
	}

#if WITH_DEV_AUTOMATION_TESTS
	namespace TestSupport
	{
		void SetSchemaApplyFailureForTest(int32 Stage)
		{
			GStateTreeSchemaApplyFailureStage = Stage;
		}

		bool ApplySchemaStringProperty(
			UStateTree* StateTree,
			UStateTreeSchema* Schema,
			const FString& PropertyName,
			const FString& Value,
			FString& OutError)
		{
#if !UE_VERSION_OLDER_THAN(5,5,0)
			FStateTreeSchemaPropertyRequest Request;
			Request.Name = PropertyName;
			Request.Value.StringValue = Value;
			Request.Value.bIsString = true;
			return ApplyStateTreeSchemaProperties(StateTree, Schema, { Request }, OutError);
#else
			OutError = TEXT("StateTree editing requires UE 5.5+");
			return false;
#endif
		}
	}
#endif
}

#if WITH_DEV_AUTOMATION_TESTS && !UE_VERSION_OLDER_THAN(5,5,0)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackStateTreeSchemaPropertiesUndoTest,
	"NeoStack.StateTree.SchemaPropertiesUndoAndRollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackStateTreeSchemaPropertiesUndoTest::RunTest(const FString& Parameters)
{
	if (!GEditor)
	{
		AddError(TEXT("GEditor is required for transaction verification"));
		return false;
	}

	UPackage* Package = CreatePackage(TEXT("/Temp/NeoStackStateTreeSchemaUndoTest"));
	Package->SetDirtyFlag(false);
	UStateTreeComponentSchema* Schema = NewObject<UStateTreeComponentSchema>(
		Package, MakeUniqueObjectName(Package, UStateTreeComponentSchema::StaticClass()), RF_Transactional);
	TestNotNull(TEXT("component schema was created"), Schema);
	if (!Schema)
	{
		return false;
	}
	auto GetContextStruct = [Schema]() -> const UStruct*
	{
		const TConstArrayView<FStateTreeExternalDataDesc> ContextDescs =
			static_cast<const UStateTreeSchema*>(Schema)->GetContextDataDescs();
		return ContextDescs.IsEmpty() ? nullptr : ContextDescs[0].Struct.Get();
	};

	TestEqual(TEXT("default context actor class"), Schema->GetContextActorClass(), AActor::StaticClass());

	FStateTreeSchemaPropertyRequest PawnRequest;
	PawnRequest.Name = TEXT("ContextActorClass");
	PawnRequest.Value.StringValue = TEXT("/Script/Engine.Pawn");
	PawnRequest.Value.bIsString = true;
	FString Error;
	TestTrue(
		TEXT("valid schema property batch applies"),
		ApplyStateTreeSchemaProperties(nullptr, Schema, { PawnRequest }, Error));
	TestTrue(TEXT("valid batch has no error"), Error.IsEmpty());
	TestEqual(TEXT("context actor class changed"), Schema->GetContextActorClass(), APawn::StaticClass());
	TestEqual(
		TEXT("derived context descriptor tracks the changed actor class"),
		GetContextStruct(),
		static_cast<const UStruct*>(APawn::StaticClass()));

	TestTrue(TEXT("schema property transaction can be undone"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("Undo restores context actor class"), Schema->GetContextActorClass(), AActor::StaticClass());
	TestEqual(
		TEXT("Undo restores derived context descriptor"),
		GetContextStruct(),
		static_cast<const UStruct*>(AActor::StaticClass()));

	Package->SetDirtyFlag(false);
	FStateTreeSchemaPropertyRequest InvalidRequest;
	InvalidRequest.Name = TEXT("PropertyThatDoesNotExist");
	InvalidRequest.Value.BoolValue = true;
	InvalidRequest.Value.bIsBool = true;
	Error.Reset();
	TArray<FStateTreeSchemaPropertyRequest> InvalidBatch{ PawnRequest, InvalidRequest };
	TestFalse(
		TEXT("invalid later property rejects the complete batch"),
		ApplyStateTreeSchemaProperties(nullptr, Schema, InvalidBatch, Error));
	TestTrue(TEXT("invalid batch reports the missing property"), Error.Contains(InvalidRequest.Name));
	TestEqual(TEXT("invalid batch leaves context actor class unchanged"), Schema->GetContextActorClass(), AActor::StaticClass());
	TestEqual(
		TEXT("invalid batch leaves derived context descriptor unchanged"),
		GetContextStruct(),
		static_cast<const UStruct*>(AActor::StaticClass()));
	TestFalse(TEXT("invalid batch preserves the original package dirty state"), Package->IsDirty());

	return true;
}

#endif

#endif
