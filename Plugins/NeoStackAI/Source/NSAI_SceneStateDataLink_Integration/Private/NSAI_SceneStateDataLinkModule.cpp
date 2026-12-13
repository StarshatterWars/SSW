#ifndef WITH_NSAI_SCENESTATEDATALINK_INTEGRATION
#define WITH_NSAI_SCENESTATEDATALINK_INTEGRATION 0
#endif
#if WITH_NSAI_SCENESTATEDATALINK_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"

#include "AvaSceneStateActor.h"
#include "DataLinkCoreTypes.h"
#include "DataLinkGraph.h"
#include "DataLinkInstance.h"
#include "DataLinkUtils.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Nodes/SceneStateMachineTaskNode.h"
#include "SceneStateBlueprint.h"
#include "SceneStateMachineGraph.h"
#include "SceneStateRunDataLinkTask.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* SceneStateDataLinkExtensionId = TEXT("neostack.scene_state_datalink");

	FNeoStackExtensionDescriptor BuildSceneStateDataLinkDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SceneStateDataLinkExtensionId;
		Descriptor.DisplayName = TEXT("Scene State Data Link");
		Descriptor.ModuleName = TEXT("NSAI_SceneStateDataLink_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("motion-design");
		Descriptor.Description = TEXT("Author Scene State Data Link task instance state from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("motion-design"), TEXT("scene-state"), TEXT("data-link"), TEXT("beta") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	bool IsUsableSceneStateActor(AAvaSceneStateActor* Actor)
	{
		return IsValid(Actor) && !Actor->IsActorBeingDestroyed() && !Actor->IsPendingKillPending();
	}

	AAvaSceneStateActor* FindSceneStateActor(UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}

		for (AAvaSceneStateActor* Actor : TActorRange<AAvaSceneStateActor>(World))
		{
			if (IsUsableSceneStateActor(Actor))
			{
				return Actor;
			}
		}
		return nullptr;
	}

	UObject* GetSceneStateBlueprintObject(AAvaSceneStateActor* Actor)
	{
		if (!Actor)
		{
			return nullptr;
		}

		if (FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(Actor->GetClass(), TEXT("SceneStateBlueprint")))
		{
			return Property->GetObjectPropertyValue(Property->ContainerPtrToValuePtr<void>(Actor));
		}
		return nullptr;
	}

	USceneStateMachineGraph* GetRootStateMachineGraph(USceneStateBlueprint* Blueprint)
	{
		if (!Blueprint)
		{
			return nullptr;
		}

		for (UEdGraph* Graph : Blueprint->StateMachineGraphs)
		{
			if (USceneStateMachineGraph* StateMachineGraph = Cast<USceneStateMachineGraph>(Graph))
			{
				return StateMachineGraph;
			}
		}
		return nullptr;
	}

	USceneStateMachineTaskNode* FindTaskNode(USceneStateMachineGraph* Graph, const FString& NodeName)
	{
		if (!Graph)
		{
			return nullptr;
		}

		for (UEdGraphNode* GraphNode : Graph->Nodes)
		{
			USceneStateMachineTaskNode* TaskNode = Cast<USceneStateMachineTaskNode>(GraphNode);
			if (TaskNode && TaskNode->GetNodeName().ToString().Equals(NodeName, ESearchCase::IgnoreCase))
			{
				return TaskNode;
			}
		}
		return nullptr;
	}

	UDataLinkGraph* ResolveDataLinkGraph(const FString& AssetPath)
	{
		if (AssetPath.IsEmpty())
		{
			return nullptr;
		}

		UObject* Asset = StaticLoadObject(UDataLinkGraph::StaticClass(), nullptr, *AssetPath);
		return Cast<UDataLinkGraph>(Asset);
	}

	FSceneStateDataLinkRequestTaskInstance* GetDataLinkTaskInstance(USceneStateMachineTaskNode* TaskNode)
	{
		if (!TaskNode)
		{
			return nullptr;
		}

		TStructView<FSceneStateTaskInstance> TaskInstance = TaskNode->GetTaskInstance();
		if (TaskInstance.GetScriptStruct() != FSceneStateDataLinkRequestTaskInstance::StaticStruct())
		{
			return nullptr;
		}
		return reinterpret_cast<FSceneStateDataLinkRequestTaskInstance*>(TaskInstance.GetMemory());
	}

	bool ApplyFieldValue(FInstancedStruct& Data, const FString& FieldName, const sol::object& Value, FString& OutError)
	{
		if (!Data.IsValid())
		{
			OutError = TEXT("input row has no valid struct data");
			return false;
		}

		UScriptStruct* Struct = const_cast<UScriptStruct*>(Data.GetScriptStruct());
		void* Memory = Data.GetMutableMemory();
		if (!Struct || !Memory)
		{
			OutError = TEXT("input row has no mutable struct memory");
			return false;
		}

		FProperty* Property = NeoLuaProperty::FindPropertyByName(Struct, FieldName);
		if (!Property)
		{
			OutError = FString::Printf(TEXT("field '%s' was not found on %s"), *FieldName, *Struct->GetName());
			return false;
		}

		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Memory);
		return NeoLuaProperty::ApplySolValueToProperty(Property, ValuePtr, nullptr, Value, OutError);
	}

	FString ReadStringField(const FInstancedStruct& Data, const FString& FieldName)
	{
		if (!Data.IsValid())
		{
			return FString();
		}

		const UScriptStruct* Struct = Data.GetScriptStruct();
		const void* Memory = Data.GetMemory();
		if (!Struct || !Memory)
		{
			return FString();
		}

		if (const FStrProperty* StringProperty = FindFProperty<FStrProperty>(Struct, *FieldName))
		{
			return StringProperty->GetPropertyValue_InContainer(Memory);
		}
		return FString();
	}

	bool ApplyInputRow(FDataLinkInputData& Input, const sol::table& Row, FString& OutError)
	{
		sol::object ValueObject = Row["value"];
		if (ValueObject != sol::lua_nil)
		{
			if (!ApplyFieldValue(Input.Data, TEXT("Value"), ValueObject, OutError))
			{
				return false;
			}
		}

		sol::object FieldsObject = Row["fields"];
		if (FieldsObject != sol::lua_nil)
		{
			if (!FieldsObject.is<sol::table>())
			{
				OutError = TEXT("input row 'fields' must be a table");
				return false;
			}

			for (auto& FieldPair : FieldsObject.as<sol::table>())
			{
				if (!FieldPair.first.is<std::string>())
				{
					continue;
				}

				if (!ApplyFieldValue(Input.Data, NeoLuaStr::ToFString(FieldPair.first.as<std::string>()), FieldPair.second, OutError))
				{
					return false;
				}
			}
		}

		return true;
	}

	int32 ResolveInputRowIndex(const FSceneStateDataLinkRequestTaskInstance& Instance, int32 DefaultIndex, const sol::table& Row)
	{
		sol::object IndexObject = Row["index"];
		if (IndexObject != sol::lua_nil && IndexObject.is<int32>())
		{
			return IndexObject.as<int32>() - 1;
		}

		sol::object NameObject = Row["name"];
		if (NameObject != sol::lua_nil && NameObject.is<std::string>())
		{
			const FString Name = NeoLuaStr::ToFString(NameObject.as<std::string>());
			for (int32 RowIndex = 0; RowIndex < Instance.InputData.Num(); ++RowIndex)
			{
				if (Instance.InputData[RowIndex].DisplayName.ToString().Equals(Name, ESearchCase::IgnoreCase))
				{
					return RowIndex;
				}
			}
			return INDEX_NONE;
		}

		return DefaultIndex;
	}

	bool ApplyInputRows(FSceneStateDataLinkRequestTaskInstance& Instance, const sol::table& Inputs, FString& OutError)
	{
		for (int32 RowIndex = 0; RowIndex < Instance.InputData.Num(); ++RowIndex)
		{
			sol::object RowObject = Inputs[RowIndex + 1];
			if (RowObject == sol::lua_nil || !RowObject.is<sol::table>())
			{
				continue;
			}

			sol::table Row = RowObject.as<sol::table>();
			const int32 TargetIndex = ResolveInputRowIndex(Instance, RowIndex, Row);
			if (!Instance.InputData.IsValidIndex(TargetIndex))
			{
				OutError = FString::Printf(TEXT("input row %d does not match a Data Link input row"), RowIndex + 1);
				return false;
			}

			if (!ApplyInputRow(Instance.InputData[TargetIndex], Row, OutError))
			{
				return false;
			}
		}
		return true;
	}

	sol::table BuildInputRowInfo(sol::state_view Lua, const FDataLinkInputData& Input, int32 Index)
	{
		sol::table Row = Lua.create_table();
		Row["index"] = Index;
		Row["display_name"] = TCHAR_TO_UTF8(*Input.DisplayName.ToString());
		Row["struct"] = Input.Data.GetScriptStruct() ? TCHAR_TO_UTF8(*Input.Data.GetScriptStruct()->GetName()) : "";
		Row["value"] = TCHAR_TO_UTF8(*ReadStringField(Input.Data, TEXT("Value")));
		if (UScriptStruct* Struct = const_cast<UScriptStruct*>(Input.Data.GetScriptStruct()))
		{
			if (const void* Memory = Input.Data.GetMemory())
			{
				Row["fields"] = NeoLuaProperty::ReadStructMemoryAsSol(Struct, Memory, Lua);
			}
		}
		return Row;
	}

	sol::table BuildTaskInfo(sol::state_view Lua, USceneStateMachineTaskNode* TaskNode, const FSceneStateDataLinkRequestTaskInstance* Instance)
	{
		sol::table Info = Lua.create_table();
		Info["ok"] = Instance != nullptr;
		if (!TaskNode || !Instance)
		{
			return Info;
		}

		Info["node_name"] = TCHAR_TO_UTF8(*TaskNode->GetNodeName().ToString());
		Info["task_struct"] = TaskNode->GetTask().GetScriptStruct() ? TCHAR_TO_UTF8(*TaskNode->GetTask().GetScriptStruct()->GetName()) : "";
		Info["task_instance_struct"] = TaskNode->GetTaskInstance().GetScriptStruct() ? TCHAR_TO_UTF8(*TaskNode->GetTaskInstance().GetScriptStruct()->GetName()) : "";
		Info["data_link_graph"] = Instance->DataLinkGraph ? TCHAR_TO_UTF8(*Instance->DataLinkGraph->GetPathName()) : "";
		Info["input_data_count"] = Instance->InputData.Num();

		sol::table Rows = Lua.create_table();
		for (int32 RowIndex = 0; RowIndex < Instance->InputData.Num(); ++RowIndex)
		{
			Rows[RowIndex + 1] = BuildInputRowInfo(Lua, Instance->InputData[RowIndex], RowIndex + 1);
		}
		Info["input_data"] = Rows;
		return Info;
	}

	sol::object ConfigureRunDataLinkTask(sol::this_state S, const std::string& NodeName, sol::optional<sol::table> Options)
	{
		sol::state_view Lua(S);
		UWorld* World = GetEditorWorld();
		AAvaSceneStateActor* Actor = FindSceneStateActor(World);
		USceneStateBlueprint* Blueprint = Cast<USceneStateBlueprint>(GetSceneStateBlueprintObject(Actor));
		USceneStateMachineGraph* Graph = GetRootStateMachineGraph(Blueprint);
		USceneStateMachineTaskNode* TaskNode = FindTaskNode(Graph, NeoLuaStr::ToFString(NodeName));
		FSceneStateDataLinkRequestTaskInstance* Instance = GetDataLinkTaskInstance(TaskNode);
		if (!Actor || !Blueprint || !Graph || !TaskNode || !Instance)
		{
			return sol::lua_nil;
		}

		const FScopedTransaction Tx(NSLOCTEXT("NSAI_SceneStateDataLink", "ConfigureRunDataLinkTask", "NeoStack Configure Scene State Data Link Task"));
		TaskNode->Modify();
		Blueprint->Modify();

		if (Options)
		{
			sol::table Opts = *Options;
			sol::object GraphObject = Opts["graph"];
			if (GraphObject != sol::lua_nil && GraphObject.is<std::string>())
			{
				UDataLinkGraph* DataLinkGraph = ResolveDataLinkGraph(NeoLuaStr::ToFString(GraphObject.as<std::string>()));
				if (!DataLinkGraph)
				{
					return sol::lua_nil;
				}
				Instance->DataLinkGraph = DataLinkGraph;
				UE::DataLink::SetInputData(DataLinkGraph, Instance->InputData);
			}

			sol::object InputsObject = Opts["inputs"];
			if (InputsObject != sol::lua_nil && InputsObject.is<sol::table>())
			{
				FString ApplyError;
				if (!ApplyInputRows(*Instance, InputsObject.as<sol::table>(), ApplyError))
				{
					UE_LOG(LogTemp, Warning, TEXT("SceneStateDataLink configure inputs failed: %s"), *ApplyError);
					return sol::lua_nil;
				}
			}
		}

		Blueprint->MarkPackageDirty();
		return sol::make_object(S, BuildTaskInfo(Lua, TaskNode, Instance));
	}

	void BindSceneStateDataLinkLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("scene_state_datalink_configure_task", [](sol::this_state S, const std::string& NodeName, sol::optional<sol::table> Options) -> sol::object
		{
			return ConfigureRunDataLinkTask(S, NodeName, Options);
		});
	}
}

class FNSAI_SceneStateDataLinkModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildSceneStateDataLinkDescriptor());
		Registrar.RegisterLuaBinding(
			SceneStateDataLinkExtensionId,
			TEXT("SceneStateDataLink"),
			{
				{ TEXT("scene_state_datalink_configure_task(node_name, opts?)"), TEXT("Configure and inspect a Scene State Run Data Link task instance"), TEXT("table or nil") },
			},
			FLuaBindingFunc::CreateStatic(&BindSceneStateDataLinkLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SceneStateDataLinkExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_SceneStateDataLinkModule, NSAI_SceneStateDataLink_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISceneStateDataLinkIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISceneStateDataLinkIntegrationUnavailableModule, NSAI_SceneStateDataLink_Integration)
#endif
