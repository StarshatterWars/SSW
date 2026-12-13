#ifndef WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#define WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION 0
#endif
#if WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaStr.h"
#include <sol/sol.hpp>
#include "Tools/NeoStackToolUtils.h"

#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineLinearExecutor.h"
#include "MovieRenderPipelineSettings.h"
#include "MoviePipeline.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineSetting.h"
#include "MoviePipelineBlueprintLibrary.h"
#include "MoviePipelineConsoleVariableSetting.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "LevelSequence.h"
#include "Engine/Engine.h"
#include "Editor.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Graph/MovieGraphPipeline.h"
#include "MovieRenderQueueShared.h"

// ─── Documentation ───

static TArray<FLuaFunctionDoc> MovieRenderQueueDocs = {
	{ TEXT("mrq_add_job(sequence_path)"), TEXT("Add a render job to the queue for a Level Sequence (does NOT clear existing jobs) — returns job handle"), TEXT("job handle or nil") },
	{ TEXT("mrq_allocate_job(sequence_path)"), TEXT("Allocate a render job (clears queue first) — returns handle with find_or_add_setting, set_map, etc."), TEXT("job handle or nil") },
	{ TEXT("mrq_duplicate_job(index)"), TEXT("Duplicate a job by 1-based index — returns new job handle"), TEXT("job handle or nil") },
	{ TEXT("mrq_set_job_index(index, new_index)"), TEXT("Move a job from one 1-based index to another"), TEXT("true or nil") },
	{ TEXT("mrq_delete_job(index)"), TEXT("Delete a job from the render queue by 1-based index"), TEXT("true or nil") },
	{ TEXT("mrq_delete_all_jobs()"), TEXT("Remove all jobs from the render queue"), TEXT("true or nil") },
	{ TEXT("mrq_list_settings(filter?)"), TEXT("List available MRQ setting classes with optional name filter"), TEXT("table[]") },
	{ TEXT("mrq_render_job(job)"), TEXT("Render a single job allocated via mrq_allocate_job"), TEXT("true or nil") },
	{ TEXT("mrq_render_queue()"), TEXT("Render the full queue using the editor local executor"), TEXT("true or nil") },
	{ TEXT("mrq_is_rendering()"), TEXT("Check if a render is currently in progress"), TEXT("bool") },
	{ TEXT("mrq_render_progress()"), TEXT("Get detailed render progress — executor, per-job, and per-shot status"), TEXT("table") },
	{ TEXT("mrq_cancel_render(cancel_all?)"), TEXT("Cancel the current render — cancel_all=true cancels all remaining jobs"), TEXT("true or nil") },
	{ TEXT("mrq_get_queue()"), TEXT("Get info about the current render queue and its jobs"), TEXT("table") },
	{ TEXT("mrq_get_job(index)"), TEXT("Get a handle for an existing queue job by 1-based index"), TEXT("job handle or nil") },
	{ TEXT("mrq_open_config(asset_path)"), TEXT("Open a MoviePipelinePrimaryConfig preset asset for setting CRUD and save"), TEXT("config handle or nil") },
	{ TEXT("mrq_open_graph(asset_path)"), TEXT("Open a MovieGraphConfig preset asset for node/member/edge CRUD and save"), TEXT("graph handle or nil") },
	{ TEXT("mrq_save_queue(asset_path)"), TEXT("Save the current render queue as a reusable asset"), TEXT("true or nil") },
	{ TEXT("mrq_load_queue(asset_path)"), TEXT("Load a saved queue asset and replace the current queue"), TEXT("true or nil") },
	{ TEXT("graph:evaluate / output_settings / resolution / output_directory / branches / nodes_for_branch / nodes_for_tag / get_node_property / set_node_property / get_variable / set_variable / remove_node / insert_before / insert_after"), TEXT("Movie Render Graph methods on the mrq_open_graph handle — see help(\"MovieRenderGraph\")"), TEXT("table") },
	{ TEXT("job:output_directory() / job:evaluate(shot_index?)"), TEXT("Resolve a job's output directory and evaluate its graph preset with the job's variable assignments — see help(\"MovieRenderGraph\")"), TEXT("table") },
};

// ─── Helpers ───

UMoviePipelineQueueSubsystem* NSAIMovieRenderQueueShared::GetMRQSubsystem()
{
	if (GEditor)
	{
		return GEditor->GetEditorSubsystem<UMoviePipelineQueueSubsystem>();
	}
	return nullptr;
}

UMoviePipelineBase* NSAIMovieRenderQueueShared::GetActiveMoviePipeline(UMoviePipelineExecutorBase* Executor)
{
	UMoviePipelineLinearExecutorBase* LinearExecutor = Cast<UMoviePipelineLinearExecutorBase>(Executor);
	if (!LinearExecutor)
	{
		return nullptr;
	}
	// ActiveMoviePipeline is protected (TObjectPtr<UMoviePipelineBase>, MoviePipelineLinearExecutor.h:61) — read via reflection
	FProperty* PipelineProp = LinearExecutor->GetClass()->FindPropertyByName(TEXT("ActiveMoviePipeline"));
	FObjectProperty* ObjProp = CastField<FObjectProperty>(PipelineProp);
	if (!ObjProp)
	{
		return nullptr;
	}
	return Cast<UMoviePipelineBase>(ObjProp->GetObjectPropertyValue(ObjProp->ContainerPtrToValuePtr<void>(LinearExecutor)));
}

static TSubclassOf<UMoviePipelineExecutorBase> GetMRQEditorLocalExecutorClass()
{
	const UMovieRenderPipelineProjectSettings* ProjectSettings = GetDefault<UMovieRenderPipelineProjectSettings>();
	if (!ProjectSettings)
	{
		return nullptr;
	}

	return ProjectSettings->DefaultLocalExecutor.TryLoadClass<UMoviePipelineExecutorBase>();
}

static constexpr const char* MRQJobIdentityKey = "__nsai_mrq_job_identity";

static FString GetMRQJobIdentity(UMoviePipelineExecutorJob* Job)
{
	return Job ? FString::Printf(TEXT("%p"), Job) : FString();
}

static UMoviePipelineExecutorJob* ResolveMRQJobHandle(UMoviePipelineQueue* Queue, sol::table JobHandle)
{
	if (!Queue)
	{
		return nullptr;
	}

	sol::optional<std::string> JobIdentity = JobHandle.get<sol::optional<std::string>>(MRQJobIdentityKey);
	if (!JobIdentity.has_value() || JobIdentity->empty())
	{
		return nullptr;
	}

	const FString ExpectedIdentity = NeoLuaStr::ToFString(*JobIdentity);
	for (UMoviePipelineExecutorJob* CandidateJob : Queue->GetJobs())
	{
		if (CandidateJob && GetMRQJobIdentity(CandidateJob) == ExpectedIdentity)
		{
			return CandidateJob;
		}
	}

	return nullptr;
}

UWorld* NSAIMovieRenderQueueShared::ResolveMRQDefaultMapWorld()
{
	if (GEditor)
	{
		for (const FWorldContext& WorldContext : GEditor->GetWorldContexts())
		{
			if (WorldContext.WorldType == EWorldType::Editor && WorldContext.World())
			{
				return WorldContext.World();
			}
		}
	}

	if (GEngine)
	{
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			if (WorldContext.World())
			{
				return WorldContext.World();
			}
		}
	}

	return nullptr;
}

// Resolve a setting class name (exact, prefix-stripped, or partial match)
static UClass* ResolveMRQSettingClass(const FString& InClassName)
{
	FString FClassName = InClassName;
	if (!FClassName.StartsWith(TEXT("U")))
		FClassName = TEXT("U") + FClassName;

	// Exact match (with or without U prefix)
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(UMoviePipelineSetting::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract))
		{
			if (It->GetName() == FClassName || It->GetName() == FClassName.Mid(1))
			{
				return *It;
			}
		}
	}

	// Partial match
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(UMoviePipelineSetting::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract))
		{
			if (It->GetName().Contains(FClassName.Mid(1)))
			{
				return *It;
			}
		}
	}

	return nullptr;
}

UClass* NSAIMovieRenderQueueShared::ResolveMovieGraphNodeClass(const FString& InClassName)
{
	FString ClassName = InClassName;
	if (!ClassName.StartsWith(TEXT("U")))
	{
		ClassName = TEXT("U") + ClassName;
	}

	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (!It->IsChildOf(UMovieGraphNode::StaticClass())) continue;
		if (It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)) continue;
		if (It->GetName() == ClassName || It->GetName() == ClassName.Mid(1))
		{
			return *It;
		}
	}

	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (!It->IsChildOf(UMovieGraphNode::StaticClass())) continue;
		if (It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)) continue;
		if (It->GetName().Contains(ClassName.Mid(1)))
		{
			return *It;
		}
	}

	return nullptr;
}

bool NSAIMovieRenderQueueShared::SaveMRQObjectPackage(UObject* Asset, FLuaSessionData& Session, const TCHAR* Context)
{
	if (!Asset)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> asset no longer valid"), Context));
		return false;
	}

	UPackage* Package = Asset->GetPackage();
	if (!Package)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> asset has no package"), Context));
		return false;
	}
	if (!Session.EnsurePackageEditable(Package, Context, /*bForceRefresh=*/true))
	{
		return false;
	}

	Asset->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(Asset);

	const FString PackageName = Package->GetName();
	const FString PackageFilename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	FSavePackageResultStruct SaveResult = UPackage::Save(Package, Asset, *PackageFilename, SaveArgs);
	if (SaveResult.Result != ESavePackageResult::Success)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> save failed for '%s'"), Context, *PackageName));
		return false;
	}

	Session.Log(FString::Printf(TEXT("[OK] %s -> saved '%s'"), Context, *PackageName));
	return true;
}

static FString PinLabelToString(const FName& Label)
{
	return Label.IsNone() ? FString() : Label.ToString();
}

sol::table NSAIMovieRenderQueueShared::BuildMovieGraphNodeInfo(sol::state_view& Lua, UMovieGraphNode* Node)
{
	sol::table Info = Lua.create_table();
	if (!Node)
	{
		return Info;
	}

	Info["id"] = std::string(TCHAR_TO_UTF8(*Node->GetGuid().ToString(EGuidFormats::DigitsWithHyphens)));
	Info["class"] = std::string(TCHAR_TO_UTF8(*Node->GetClass()->GetName()));
	Info["disabled"] = Node->IsDisabled();
	Info["input_pin_count"] = Node->GetInputPins().Num();
	Info["output_pin_count"] = Node->GetOutputPins().Num();

	sol::table Inputs = Lua.create_table();
	int32 InputIndex = 1;
	for (UMovieGraphPin* Pin : Node->GetInputPins())
	{
		if (!Pin) continue;
		sol::table PinInfo = Lua.create_table();
		PinInfo["label"] = std::string(TCHAR_TO_UTF8(*PinLabelToString(Pin->Properties.Label)));
		PinInfo["edge_count"] = Pin->EdgeCount();
		PinInfo["is_branch"] = Pin->Properties.bIsBranch;
		Inputs[InputIndex++] = PinInfo;
	}
	Info["inputs"] = Inputs;

	sol::table Outputs = Lua.create_table();
	int32 OutputIndex = 1;
	for (UMovieGraphPin* Pin : Node->GetOutputPins())
	{
		if (!Pin) continue;
		sol::table PinInfo = Lua.create_table();
		PinInfo["label"] = std::string(TCHAR_TO_UTF8(*PinLabelToString(Pin->Properties.Label)));
		PinInfo["edge_count"] = Pin->EdgeCount();
		PinInfo["is_branch"] = Pin->Properties.bIsBranch;
		Outputs[OutputIndex++] = PinInfo;
	}
	Info["outputs"] = Outputs;

	sol::table Tags = Lua.create_table();
	for (int32 TagIndex = 0; TagIndex < Node->ScriptTags.Num(); ++TagIndex)
	{
		Tags[TagIndex + 1] = std::string(TCHAR_TO_UTF8(*Node->ScriptTags[TagIndex]));
	}
	Info["script_tags"] = Tags;
	Info["script_tag_count"] = Node->ScriptTags.Num();

	return Info;
}

UMovieGraphNode* NSAIMovieRenderQueueShared::FindMovieGraphNodeById(UMovieGraphConfig* Graph, const FString& NodeId)
{
	if (!Graph)
	{
		return nullptr;
	}

	if (NodeId.Equals(TEXT("input"), ESearchCase::IgnoreCase))
	{
		return Graph->GetInputNode();
	}
	if (NodeId.Equals(TEXT("output"), ESearchCase::IgnoreCase))
	{
		return Graph->GetOutputNode();
	}

	for (UMovieGraphNode* Node : Graph->GetNodes())
	{
		if (Node && Node->GetGuid().ToString(EGuidFormats::DigitsWithHyphens).Equals(NodeId, ESearchCase::IgnoreCase))
		{
			return Node;
		}
	}

	return nullptr;
}

bool NSAIMovieRenderQueueShared::AddLabeledEdgeChecked(UMovieGraphConfig* Graph, UMovieGraphNode* FromNode, const FName& FromLabel, UMovieGraphNode* ToNode, const FName& ToLabel)
{
	if (!Graph || !FromNode || !ToNode)
	{
		return false;
	}
	UMovieGraphPin* FromPin = FromNode->GetOutputPin(FromLabel);
	UMovieGraphPin* ToPin = ToNode->GetInputPin(ToLabel);
	if (!FromPin || !ToPin || !FromPin->CanCreateConnection(ToPin))
	{
		return false;
	}
	// Return value deliberately ignored: it reports whether an older edge was broken.
	Graph->AddLabeledEdge(FromNode, FromLabel, ToNode, ToLabel);
	return ToPin->GetAllConnectedPins().Contains(FromPin);
}

FName NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(const UMovieGraphNode* Node, const FString& Requested, bool bOutputPin, bool& bOutMapped)
{
	bOutMapped = false;
	const FName RequestedLabel = Requested.IsEmpty() ? FName(NAME_None) : FName(*Requested);
	if (!Node)
	{
		return RequestedLabel;
	}
	const TArray<UMovieGraphPin*>& Pins = bOutputPin ? Node->GetOutputPins() : Node->GetInputPins();
	const UMovieGraphPin* OnlyBranchPin = nullptr;
	int32 BranchPinCount = 0;
	for (const UMovieGraphPin* Pin : Pins)
	{
		if (!Pin)
		{
			continue;
		}
		if (Pin->Properties.Label == RequestedLabel)
		{
			return RequestedLabel;
		}
		if (Pin->Properties.bIsBranch)
		{
			++BranchPinCount;
			OnlyBranchPin = Pin;
		}
	}
	// Setting nodes carry one unlabelled branch pin per side (MovieGraphNode.cpp:666-678);
	// a named request such as "Globals" means "the branch pin" on those nodes.
	if (BranchPinCount == 1 && OnlyBranchPin && OnlyBranchPin->Properties.Label.IsNone() && !RequestedLabel.IsNone())
	{
		bOutMapped = true;
		return NAME_None;
	}
	return RequestedLabel;
}

static sol::table BuildConfigHandle(sol::state_view& Lua, TWeakObjectPtr<UMoviePipelinePrimaryConfig> WeakConfig, FLuaSessionData& Session);
static sol::table BuildGraphHandle(sol::state_view& Lua, TWeakObjectPtr<UMovieGraphConfig> WeakGraph, FLuaSessionData& Session);

// Build a Lua setting handle with get/set/list_properties for the given setting
static sol::table BuildSettingHandle(sol::state_view& Lua, TWeakObjectPtr<UMoviePipelineSetting> WeakSetting, FLuaSessionData& Session)
{
	sol::table SettingHandle = Lua.create_table();

	UMoviePipelineSetting* Setting = WeakSetting.Get();
	if (Setting)
	{
		SettingHandle["_name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetName()));
	}

	SettingHandle.set_function("info", [WeakSetting, &Session](sol::table, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineSetting* S = WeakSetting.Get();
		if (!S) { Session.Log(TEXT("[FAIL] setting:info -> setting no longer valid")); return sol::lua_nil; }

		sol::table Info = L.create_table();
		Info["name"] = std::string(TCHAR_TO_UTF8(*S->GetClass()->GetName()));
		Info["display_name"] = std::string(TCHAR_TO_UTF8(*S->GetClass()->GetDisplayNameText().ToString()));
		Info["is_enabled"] = S->IsEnabled();
		Info["valid_on_primary"] = S->IsValidOnPrimary();
		Info["valid_on_shots"] = S->IsValidOnShots();
		return sol::make_object(L, Info);
	});

	SettingHandle.set_function("set_enabled", [WeakSetting, &Session](sol::table, bool bEnabled, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineSetting* S = WeakSetting.Get();
		if (!S) { Session.Log(TEXT("[FAIL] setting:set_enabled -> setting no longer valid")); return sol::lua_nil; }
		S->Modify();
		S->SetIsEnabled(bEnabled);
		S->MarkPackageDirty();
		return sol::make_object(L, S->IsEnabled() == bEnabled);
	});

	SettingHandle.set_function("get", [WeakSetting, &Session](sol::table, const std::string& PropName, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineSetting* S = WeakSetting.Get();
		if (!S) { Session.Log(TEXT("[FAIL] get -> setting no longer valid")); return sol::lua_nil; }
		FString FPropName = NeoLuaStr::ToFString(PropName);
		FProperty* Prop = S->GetClass()->FindPropertyByName(*FPropName);
		if (!Prop) return sol::lua_nil;
		FString Value;
		Prop->ExportTextItem_InContainer(Value, S, nullptr, nullptr, PPF_None);
		return sol::make_object(L, std::string(TCHAR_TO_UTF8(*Value)));
	});

	SettingHandle.set_function("set", [WeakSetting, &Session](sol::table, const std::string& PropName, const std::string& Value)
	{
		UMoviePipelineSetting* S = WeakSetting.Get();
		if (!S) { Session.Log(TEXT("[FAIL] set -> setting no longer valid")); return; }
		FString FPropName = NeoLuaStr::ToFString(PropName);
		FString FValue = NeoLuaStr::ToFString(Value);
		FProperty* Prop = NeoLuaProperty::FindPropertyByName(S->GetClass(), FPropName);
		if (!Prop)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set -> property '%s' not found"), *FPropName));
			return;
		}
		S->Modify();
		S->PreEditChange(Prop);
		FString Error;
		if (NeoLuaProperty::SetPropertyValueFromStringSafe(
			Prop,
			Prop->ContainerPtrToValuePtr<void>(S),
			S,
			FValue,
			Error))
		{
			FPropertyChangedEvent PropEvent(Prop, EPropertyChangeType::ValueSet);
			S->PostEditChangeProperty(PropEvent);
			Session.Log(FString::Printf(TEXT("[OK] set %s = %s"), *FPropName, *FValue));
		}
		else
		{
			FPropertyChangedEvent FailEvent(Prop, EPropertyChangeType::Unspecified);
			S->PostEditChangeProperty(FailEvent);
			Session.Log(FString::Printf(TEXT("[FAIL] set -> failed to set '%s' = '%s' (%s)"), *FPropName, *FValue, *Error));
		}
	});

	SettingHandle.set_function("list_properties", [WeakSetting, &Session](sol::table, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineSetting* S = WeakSetting.Get();
		if (!S) { Session.Log(TEXT("[FAIL] list_properties -> setting no longer valid")); return sol::lua_nil; }
		sol::table Result = L.create_table();
		int32 Idx = 1;
		for (TFieldIterator<FProperty> It(S->GetClass()); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				FString Value;
				It->ExportTextItem_InContainer(Value, S, nullptr, nullptr, PPF_None);
				sol::table Entry = L.create_table();
				Entry["name"] = std::string(TCHAR_TO_UTF8(*It->GetName()));
				Entry["type"] = std::string(TCHAR_TO_UTF8(*It->GetCPPType()));
				Entry["value"] = std::string(TCHAR_TO_UTF8(*Value));
				Result[Idx++] = Entry;
			}
		}
		return sol::make_object(L, Result);
	});

	SettingHandle.set_function("add_or_update_console_variable", [WeakSetting, &Session](sol::table, const std::string& Name, double Value, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineConsoleVariableSetting* CVarSetting = Cast<UMoviePipelineConsoleVariableSetting>(WeakSetting.Get());
		if (!CVarSetting) { Session.Log(TEXT("[FAIL] add_or_update_console_variable -> setting is not MoviePipelineConsoleVariableSetting")); return sol::lua_nil; }
		CVarSetting->Modify();
		const bool bResult = CVarSetting->AddOrUpdateConsoleVariable(NeoLuaStr::ToFString(Name), static_cast<float>(Value));
		CVarSetting->MarkPackageDirty();
		return sol::make_object(L, bResult);
	});

	SettingHandle.set_function("remove_console_variable", [WeakSetting, &Session](sol::table, const std::string& Name, sol::optional<bool> RemoveAllOpt, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineConsoleVariableSetting* CVarSetting = Cast<UMoviePipelineConsoleVariableSetting>(WeakSetting.Get());
		if (!CVarSetting) { Session.Log(TEXT("[FAIL] remove_console_variable -> setting is not MoviePipelineConsoleVariableSetting")); return sol::lua_nil; }
		CVarSetting->Modify();
		const bool bResult = CVarSetting->RemoveConsoleVariable(NeoLuaStr::ToFString(Name), RemoveAllOpt.value_or(false));
		CVarSetting->MarkPackageDirty();
		return sol::make_object(L, bResult);
	});

	SettingHandle.set_function("set_console_variable_enabled", [WeakSetting, &Session](sol::table, const std::string& Name, bool bEnabled, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineConsoleVariableSetting* CVarSetting = Cast<UMoviePipelineConsoleVariableSetting>(WeakSetting.Get());
		if (!CVarSetting) { Session.Log(TEXT("[FAIL] set_console_variable_enabled -> setting is not MoviePipelineConsoleVariableSetting")); return sol::lua_nil; }
		CVarSetting->Modify();
		const bool bResult = CVarSetting->UpdateConsoleVariableEnableState(NeoLuaStr::ToFString(Name), bEnabled);
		CVarSetting->MarkPackageDirty();
		return sol::make_object(L, bResult);
	});

	SettingHandle.set_function("list_console_variables", [WeakSetting, &Session](sol::table, sol::this_state S2) -> sol::object
	{
		sol::state_view L(S2);
		UMoviePipelineConsoleVariableSetting* CVarSetting = Cast<UMoviePipelineConsoleVariableSetting>(WeakSetting.Get());
		if (!CVarSetting) { Session.Log(TEXT("[FAIL] list_console_variables -> setting is not MoviePipelineConsoleVariableSetting")); return sol::lua_nil; }
		sol::table Result = L.create_table();
		TArray<FMoviePipelineConsoleVariableEntry> Entries = CVarSetting->GetConsoleVariables();
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			sol::table Entry = L.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Entries[Index].Name));
			Entry["value"] = Entries[Index].Value;
			Entry["is_enabled"] = Entries[Index].bIsEnabled;
			Result[Index + 1] = Entry;
		}
		return sol::make_object(L, Result);
	});

	return SettingHandle;
}

static sol::table BuildConfigHandle(sol::state_view& Lua, TWeakObjectPtr<UMoviePipelinePrimaryConfig> WeakConfig, FLuaSessionData& Session)
{
	using namespace NSAIMovieRenderQueueShared;
	sol::table ConfigHandle = Lua.create_table();
	UMoviePipelinePrimaryConfig* Config = WeakConfig.Get();
	if (Config)
	{
		ConfigHandle["path"] = std::string(TCHAR_TO_UTF8(*Config->GetPathName()));
	}

	ConfigHandle.set_function("find_or_add_setting", [WeakConfig, &Session](sol::table, const std::string& ClassName, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelinePrimaryConfig* Config = WeakConfig.Get();
		if (!Config) { Session.Log(TEXT("[FAIL] config:find_or_add_setting -> config no longer valid")); return sol::lua_nil; }

		UClass* SettingClass = ResolveMRQSettingClass(NeoLuaStr::ToFString(ClassName));
		if (!SettingClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] config:find_or_add_setting -> class not found: %s"), *NeoLuaStr::ToFString(ClassName)));
			return sol::lua_nil;
		}

		UMoviePipelineSetting* Setting = Config->FindOrAddSettingByClass(SettingClass, true);
		if (!Setting)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] config:find_or_add_setting -> could not create setting: %s"), *SettingClass->GetName()));
			return sol::lua_nil;
		}

		Config->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] config:find_or_add_setting -> %s"), *SettingClass->GetName()));
		sol::table SettingHandle = BuildSettingHandle(InnerLua, TWeakObjectPtr<UMoviePipelineSetting>(Setting), Session);
		return sol::make_object(InnerLua, SettingHandle);
	});

	ConfigHandle.set_function("remove_setting", [WeakConfig, &Session](sol::table, const std::string& ClassName, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelinePrimaryConfig* Config = WeakConfig.Get();
		if (!Config) { Session.Log(TEXT("[FAIL] config:remove_setting -> config no longer valid")); return sol::lua_nil; }

		UClass* SettingClass = ResolveMRQSettingClass(NeoLuaStr::ToFString(ClassName));
		if (!SettingClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] config:remove_setting -> class not found: %s"), *NeoLuaStr::ToFString(ClassName)));
			return sol::lua_nil;
		}

		UMoviePipelineSetting* Setting = Config->FindSettingByClass(SettingClass, true);
		if (!Setting)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] config:remove_setting -> setting not found: %s"), *SettingClass->GetName()));
			return sol::lua_nil;
		}

		Config->RemoveSetting(Setting);
		Config->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] config:remove_setting -> %s"), *SettingClass->GetName()));
		return sol::make_object(InnerLua, true);
	});

	ConfigHandle.set_function("list_settings", [WeakConfig, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelinePrimaryConfig* Config = WeakConfig.Get();
		if (!Config) { Session.Log(TEXT("[FAIL] config:list_settings -> config no longer valid")); return sol::lua_nil; }

		sol::table Result = InnerLua.create_table();
		int32 Index = 1;
		for (UMoviePipelineSetting* Setting : Config->GetUserSettings())
		{
			if (!Setting) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetName()));
			Entry["display_name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetDisplayNameText().ToString()));
			Entry["is_enabled"] = Setting->IsEnabled();
			Result[Index++] = Entry;
		}
		return sol::make_object(InnerLua, Result);
	});

	ConfigHandle.set_function("info", [WeakConfig, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelinePrimaryConfig* Config = WeakConfig.Get();
		if (!Config) { Session.Log(TEXT("[FAIL] config:info -> config no longer valid")); return sol::lua_nil; }

		const TArray<UMoviePipelineSetting*> Settings = Config->GetUserSettings();
		sol::table Info = InnerLua.create_table();
		Info["path"] = std::string(TCHAR_TO_UTF8(*Config->GetPathName()));
		Info["display_name"] = std::string(TCHAR_TO_UTF8(*Config->DisplayName));
		Info["setting_count"] = Settings.Num();
		sol::table SettingsTable = InnerLua.create_table();
		int32 Index = 1;
		for (UMoviePipelineSetting* Setting : Settings)
		{
			if (!Setting) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetName()));
			Entry["is_enabled"] = Setting->IsEnabled();
			SettingsTable[Index++] = Entry;
		}
		Info["settings"] = SettingsTable;
		return sol::make_object(InnerLua, Info);
	});

	ConfigHandle.set_function("save", [WeakConfig, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		return sol::make_object(InnerLua, SaveMRQObjectPackage(WeakConfig.Get(), Session, TEXT("config:save")));
	});

	return ConfigHandle;
}

static sol::table BuildGraphHandle(sol::state_view& Lua, TWeakObjectPtr<UMovieGraphConfig> WeakGraph, FLuaSessionData& Session)
{
	using namespace NSAIMovieRenderQueueShared;
	sol::table GraphHandle = Lua.create_table();
	UMovieGraphConfig* Graph = WeakGraph.Get();
	if (Graph)
	{
		GraphHandle["path"] = std::string(TCHAR_TO_UTF8(*Graph->GetPathName()));
	}

	GraphHandle.set_function("info", [WeakGraph, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:info -> graph no longer valid")); return sol::lua_nil; }

		sol::table Info = InnerLua.create_table();
		Info["path"] = std::string(TCHAR_TO_UTF8(*Graph->GetPathName()));
		Info["node_count"] = Graph->GetNodes().Num();
		Info["variable_count"] = Graph->GetVariables(false).Num();
		Info["global_variable_count"] = Graph->GetVariables(true).Num() - Graph->GetVariables(false).Num();
		Info["input_count"] = Graph->GetInputs().Num();
		Info["output_count"] = Graph->GetOutputs().Num();

		sol::table Nodes = InnerLua.create_table();
		int32 NodeIndex = 1;
		for (UMovieGraphNode* Node : Graph->GetNodes())
		{
			if (!Node) continue;
			Nodes[NodeIndex++] = BuildMovieGraphNodeInfo(InnerLua, Node);
		}
		Info["nodes"] = Nodes;

		sol::table Variables = InnerLua.create_table();
		int32 VariableIndex = 1;
		for (UMovieGraphVariable* Variable : Graph->GetVariables(false))
		{
			if (!Variable) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Variable->GetMemberName()));
			Entry["category"] = std::string(TCHAR_TO_UTF8(*Variable->GetCategory()));
			Entry["description"] = std::string(TCHAR_TO_UTF8(*Variable->Description));
			Variables[VariableIndex++] = Entry;
		}
		Info["variables"] = Variables;

		sol::table Inputs = InnerLua.create_table();
		int32 InputIndex = 1;
		for (UMovieGraphInput* Input : Graph->GetInputs())
		{
			if (!Input) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Input->GetMemberName()));
			Entry["description"] = std::string(TCHAR_TO_UTF8(*Input->Description));
			Entry["is_branch"] = Input->bIsBranch;
			Inputs[InputIndex++] = Entry;
		}
		Info["inputs"] = Inputs;

		sol::table Outputs = InnerLua.create_table();
		int32 OutputIndex = 1;
		for (UMovieGraphOutput* Output : Graph->GetOutputs())
		{
			if (!Output) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Output->GetMemberName()));
			Entry["description"] = std::string(TCHAR_TO_UTF8(*Output->Description));
			Entry["is_branch"] = Output->bIsBranch;
			Outputs[OutputIndex++] = Entry;
		}
		Info["outputs"] = Outputs;

		return sol::make_object(InnerLua, Info);
	});

	GraphHandle.set_function("add_variable", [WeakGraph, &Session](sol::table, const std::string& Name, sol::optional<std::string> CategoryOpt, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:add_variable -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphVariable* Variable = Graph->AddVariable(*NeoLuaStr::ToFString(Name));
		if (!Variable) { Session.Log(TEXT("[FAIL] graph:add_variable -> AddVariable failed")); return sol::lua_nil; }
		if (CategoryOpt.has_value())
		{
			Variable->SetCategory(NeoLuaStr::ToFString(*CategoryOpt));
		}
		Graph->MarkPackageDirty();
		return sol::make_object(InnerLua, true);
	});

	GraphHandle.set_function("add_input", [WeakGraph, &Session](sol::table, const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:add_input -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphInput* Input = Graph->AddInput(FText::FromString(NeoLuaStr::ToFString(Name)));
		if (!Input) { Session.Log(TEXT("[FAIL] graph:add_input -> AddInput failed")); return sol::lua_nil; }
		Graph->MarkPackageDirty();
		return sol::make_object(InnerLua, true);
	});

	GraphHandle.set_function("add_output", [WeakGraph, &Session](sol::table, const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:add_output -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphOutput* Output = Graph->AddOutput(FText::FromString(NeoLuaStr::ToFString(Name)));
		if (!Output) { Session.Log(TEXT("[FAIL] graph:add_output -> AddOutput failed")); return sol::lua_nil; }
		Graph->MarkPackageDirty();
		return sol::make_object(InnerLua, true);
	});

	GraphHandle.set_function("delete_member", [WeakGraph, &Session](sol::table, const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:delete_member -> graph no longer valid")); return sol::lua_nil; }
		const FString MemberName = NeoLuaStr::ToFString(Name);
		for (UMovieGraphVariable* Variable : Graph->GetVariables(false))
		{
			if (Variable && Variable->GetMemberName() == MemberName)
			{
				const bool bDeleted = Graph->DeleteMember(Variable);
				Graph->MarkPackageDirty();
				return sol::make_object(InnerLua, bDeleted);
			}
		}
		for (UMovieGraphInput* Input : Graph->GetInputs())
		{
			if (Input && Input->GetMemberName() == MemberName)
			{
				const bool bDeleted = Graph->DeleteMember(Input);
				Graph->MarkPackageDirty();
				return sol::make_object(InnerLua, bDeleted);
			}
		}
		for (UMovieGraphOutput* Output : Graph->GetOutputs())
		{
			if (Output && Output->GetMemberName() == MemberName)
			{
				const bool bDeleted = Graph->DeleteMember(Output);
				Graph->MarkPackageDirty();
				return sol::make_object(InnerLua, bDeleted);
			}
		}
		Session.Log(FString::Printf(TEXT("[FAIL] graph:delete_member -> member not found: %s"), *MemberName));
		return sol::lua_nil;
	});

	GraphHandle.set_function("add_node", [WeakGraph, &Session](sol::table, const std::string& ClassName, sol::optional<std::string> ScriptTagOpt, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:add_node -> graph no longer valid")); return sol::lua_nil; }
		UClass* NodeClass = ResolveMovieGraphNodeClass(NeoLuaStr::ToFString(ClassName));
		if (!NodeClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] graph:add_node -> class not found: %s"), *NeoLuaStr::ToFString(ClassName)));
			return sol::lua_nil;
		}
		UMovieGraphNode* Node = Graph->CreateNodeByClass(NodeClass);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] graph:add_node -> CreateNodeByClass failed: %s"), *NodeClass->GetName()));
			return sol::lua_nil;
		}
		if (ScriptTagOpt.has_value())
		{
			Node->ScriptTags.Add(NeoLuaStr::ToFString(*ScriptTagOpt));
		}
		Graph->MarkPackageDirty();
		return sol::make_object(InnerLua, BuildMovieGraphNodeInfo(InnerLua, Node));
	});

	GraphHandle.set_function("set_node_disabled", [WeakGraph, &Session](sol::table, const std::string& NodeId, bool bDisabled, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:set_node_disabled -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphNode* Node = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(NodeId));
		if (!Node) { Session.Log(TEXT("[FAIL] graph:set_node_disabled -> node not found")); return sol::lua_nil; }
		Node->SetDisabled(bDisabled);
		Graph->MarkPackageDirty();
		return sol::make_object(InnerLua, true);
	});

	GraphHandle.set_function("connect", [WeakGraph, &Session](sol::table, const std::string& FromNodeId, const std::string& FromPin, const std::string& ToNodeId, const std::string& ToPin, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:connect -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphNode* FromNode = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(FromNodeId));
		UMovieGraphNode* ToNode = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(ToNodeId));
		if (!FromNode || !ToNode) { Session.Log(TEXT("[FAIL] graph:connect -> node not found")); return sol::lua_nil; }
		bool bFromMapped = false;
		bool bToMapped = false;
		const FName FromLabel = ResolveMovieGraphPinLabel(FromNode, NeoLuaStr::ToFString(FromPin), /*bOutputPin=*/true, bFromMapped);
		const FName ToLabel = ResolveMovieGraphPinLabel(ToNode, NeoLuaStr::ToFString(ToPin), /*bOutputPin=*/false, bToMapped);
		if (bFromMapped || bToMapped)
		{
			Session.Log(FString::Printf(TEXT("[INFO] graph:connect -> '%s'/'%s' mapped onto the node's single unlabelled branch pin (setting nodes have no named pins)"),
				UTF8_TO_TCHAR(FromPin.c_str()), UTF8_TO_TCHAR(ToPin.c_str())));
		}
		const bool bConnected = AddLabeledEdgeChecked(Graph, FromNode, FromLabel, ToNode, ToLabel);
		if (bConnected)
		{
			Graph->MarkPackageDirty();
		}
		return sol::make_object(InnerLua, bConnected);
	});

	GraphHandle.set_function("disconnect", [WeakGraph, &Session](sol::table, const std::string& FromNodeId, const std::string& FromPin, const std::string& ToNodeId, const std::string& ToPin, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:disconnect -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphNode* FromNode = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(FromNodeId));
		UMovieGraphNode* ToNode = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(ToNodeId));
		if (!FromNode || !ToNode) { Session.Log(TEXT("[FAIL] graph:disconnect -> node not found")); return sol::lua_nil; }
		bool bFromMapped = false;
		bool bToMapped = false;
		const FName FromLabel = ResolveMovieGraphPinLabel(FromNode, NeoLuaStr::ToFString(FromPin), /*bOutputPin=*/true, bFromMapped);
		const FName ToLabel = ResolveMovieGraphPinLabel(ToNode, NeoLuaStr::ToFString(ToPin), /*bOutputPin=*/false, bToMapped);
		const bool bDisconnected = Graph->RemoveLabeledEdge(FromNode, FromLabel, ToNode, ToLabel);
		if (bDisconnected)
		{
			Graph->MarkPackageDirty();
		}
		return sol::make_object(InnerLua, bDisconnected);
	});

	GraphHandle.set_function("save", [WeakGraph, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		return sol::make_object(InnerLua, SaveMRQObjectPackage(WeakGraph.Get(), Session, TEXT("graph:save")));
	});

	// Movie Render Graph evaluation / resolution / variable / node-search methods (LuaBinding_MovieRenderGraph.cpp)
	NSAIMovieRenderGraph::ExtendGraphHandle(Lua, GraphHandle, WeakGraph, Session);

	return GraphHandle;
}

// Build a Lua job handle for the given job with all sub-methods
static sol::table BuildJobHandle(sol::state_view& Lua, UMoviePipelineExecutorJob* Job, FLuaSessionData& Session)
{
	TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob(Job);

	sol::table JobHandle = Lua.create_table();
	JobHandle["sequence"] = std::string(TCHAR_TO_UTF8(*Job->Sequence.GetAssetPathString()));
	JobHandle[MRQJobIdentityKey] = std::string(TCHAR_TO_UTF8(*GetMRQJobIdentity(Job)));

	// job:find_or_add_setting(class_name)
	JobHandle.set_function("find_or_add_setting", [WeakJob, &Session](sol::table /*self*/, const std::string& ClassName, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] find_or_add_setting -> job no longer valid")); return sol::lua_nil; }

		FString FClassName = NeoLuaStr::ToFString(ClassName);
		UClass* SettingClass = ResolveMRQSettingClass(FClassName);
		if (!SettingClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] find_or_add_setting -> class not found: %s"), *FClassName));
			return sol::lua_nil;
		}

		UMoviePipelineConfigBase* Config = J->GetConfiguration();
		if (!Config)
		{
			Session.Log(TEXT("[FAIL] find_or_add_setting -> job has no configuration"));
			return sol::lua_nil;
		}

		UMoviePipelineSetting* Setting = Config->FindOrAddSettingByClass(SettingClass, true);
		if (!Setting)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] find_or_add_setting -> could not create setting: %s"), *SettingClass->GetName()));
			return sol::lua_nil;
		}

		sol::table SettingHandle = BuildSettingHandle(InnerLua, TWeakObjectPtr<UMoviePipelineSetting>(Setting), Session);
		Session.Log(FString::Printf(TEXT("[OK] find_or_add_setting -> %s"), *SettingClass->GetName()));
		return sol::make_object(InnerLua, SettingHandle);
	});

	// job:remove_setting(class_name)
	JobHandle.set_function("remove_setting", [WeakJob, &Session](sol::table, const std::string& ClassName, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] remove_setting -> job no longer valid")); return sol::lua_nil; }

		FString FClassName = NeoLuaStr::ToFString(ClassName);
		UClass* SettingClass = ResolveMRQSettingClass(FClassName);
		if (!SettingClass)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] remove_setting -> class not found: %s"), *FClassName));
			return sol::lua_nil;
		}

		UMoviePipelineConfigBase* Config = J->GetConfiguration();
		if (!Config)
		{
			Session.Log(TEXT("[FAIL] remove_setting -> job has no configuration"));
			return sol::lua_nil;
		}

		UMoviePipelineSetting* Setting = Config->FindSettingByClass(SettingClass, true);
		if (!Setting)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] remove_setting -> setting not found: %s"), *SettingClass->GetName()));
			return sol::lua_nil;
		}

		Config->RemoveSetting(Setting);
		Session.Log(FString::Printf(TEXT("[OK] remove_setting -> removed %s"), *SettingClass->GetName()));
		return sol::make_object(InnerLua, true);
	});

	// job:list_settings()
	JobHandle.set_function("list_settings", [WeakJob, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] list_settings -> job no longer valid")); return sol::lua_nil; }

		UMoviePipelineConfigBase* Config = J->GetConfiguration();
		if (!Config) { Session.Log(TEXT("[FAIL] list_settings -> job has no configuration")); return sol::lua_nil; }

		TArray<UMoviePipelineSetting*> Settings = Config->GetUserSettings();
		sol::table Result = InnerLua.create_table();
		int32 Idx = 1;
		for (UMoviePipelineSetting* Setting : Settings)
		{
			if (!Setting) continue;
			sol::table Entry = InnerLua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetName()));
			Entry["display_name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetDisplayNameText().ToString()));
			Entry["is_enabled"] = Setting->IsEnabled();
			Result[Idx++] = Entry;
		}
		return sol::make_object(InnerLua, Result);
	});

	// job:set_map(map_path)
	JobHandle.set_function("set_map", [WeakJob, &Session](sol::table, const std::string& MapPath)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_map -> job no longer valid")); return; }
		FString FMapPath = NeoLuaStr::ToFString(MapPath);
		J->Map = FSoftObjectPath(FMapPath);
		Session.Log(FString::Printf(TEXT("[OK] set_map -> %s"), *FMapPath));
	});

	// job:set_author(name)
	JobHandle.set_function("set_author", [WeakJob, &Session](sol::table, const std::string& Author)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_author -> job no longer valid")); return; }
		J->Author = NeoLuaStr::ToFString(Author);
		Session.Log(FString::Printf(TEXT("[OK] set_author -> %s"), *J->Author));
	});

	// job:set_job_name(name)
	JobHandle.set_function("set_job_name", [WeakJob, &Session](sol::table, const std::string& Name)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_job_name -> job no longer valid")); return; }
		J->JobName = NeoLuaStr::ToFString(Name);
		Session.Log(FString::Printf(TEXT("[OK] set_job_name -> %s"), *J->JobName));
	});

	// job:set_comment(text)
	JobHandle.set_function("set_comment", [WeakJob, &Session](sol::table, const std::string& Text)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_comment -> job no longer valid")); return; }
		J->Comment = NeoLuaStr::ToFString(Text);
		Session.Log(FString::Printf(TEXT("[OK] set_comment -> %s"), *J->Comment));
	});

	// job:set_enabled(bool)
	JobHandle.set_function("set_enabled", [WeakJob, &Session](sol::table, bool bEnabled)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_enabled -> job no longer valid")); return; }
		J->SetIsEnabled(bEnabled);
		Session.Log(FString::Printf(TEXT("[OK] set_enabled -> %s"), bEnabled ? TEXT("true") : TEXT("false")));
	});

	// job:set_consumed(bool)
	JobHandle.set_function("set_consumed", [WeakJob, &Session](sol::table, bool bConsumed)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_consumed -> job no longer valid")); return; }
		J->SetConsumed(bConsumed);
		Session.Log(FString::Printf(TEXT("[OK] set_consumed -> %s"), bConsumed ? TEXT("true") : TEXT("false")));
	});

	// job:is_consumed()
	JobHandle.set_function("is_consumed", [WeakJob](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) return sol::lua_nil;
		return sol::make_object(L, J->IsConsumed());
	});

	// job:set_sequence(sequence_path)
	JobHandle.set_function("set_sequence", [WeakJob, &Session](sol::table, const std::string& SequencePath)
	{
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_sequence -> job no longer valid")); return; }
		FString SeqPath = NeoLuaStr::ToFString(SequencePath);
		if (!SeqPath.StartsWith(TEXT("/")))
			SeqPath = TEXT("/Game/") + SeqPath;
		J->SetSequence(FSoftObjectPath(SeqPath));
		Session.Log(FString::Printf(TEXT("[OK] set_sequence -> %s"), *SeqPath));
	});

	// job:set_config(asset_path)
	JobHandle.set_function("set_config", [WeakJob, &Session](sol::table, const std::string& ConfigPath, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_config -> job no longer valid")); return sol::lua_nil; }

		FString FullPath = NeoLuaStr::ToFString(ConfigPath);
		if (!FullPath.StartsWith(TEXT("/")))
		{
			FullPath = TEXT("/Game/") + FullPath;
		}

		UMoviePipelinePrimaryConfig* Config = NeoLuaAsset::Resolve<UMoviePipelinePrimaryConfig>(FullPath);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_config -> config asset not found: %s"), *FullPath));
			return sol::lua_nil;
		}

		J->SetPresetOrigin(Config);
		Session.Log(FString::Printf(TEXT("[OK] set_config -> %s"), *FullPath));
		return sol::make_object(InnerLua, true);
	});

	// job:set_graph(asset_path)
	JobHandle.set_function("set_graph", [WeakJob, &Session](sol::table, const std::string& GraphPath, sol::optional<bool> UpdateAssignmentsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view InnerLua(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] set_graph -> job no longer valid")); return sol::lua_nil; }

		FString FullPath = NeoLuaStr::ToFString(GraphPath);
		if (!FullPath.StartsWith(TEXT("/")))
		{
			FullPath = TEXT("/Game/") + FullPath;
		}

		UMovieGraphConfig* Graph = NeoLuaAsset::Resolve<UMovieGraphConfig>(FullPath);
		if (!Graph)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_graph -> graph asset not found: %s"), *FullPath));
			return sol::lua_nil;
		}

		J->SetGraphPreset(Graph, UpdateAssignmentsOpt.value_or(true));
		Session.Log(FString::Printf(TEXT("[OK] set_graph -> %s"), *FullPath));
		return sol::make_object(InnerLua, true);
	});

	// job:info()
	JobHandle.set_function("info", [WeakJob, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMoviePipelineExecutorJob* J = WeakJob.Get();
		if (!J) { Session.Log(TEXT("[FAIL] info -> job no longer valid")); return sol::lua_nil; }

		sol::table Info = L.create_table();
		Info["sequence"] = std::string(TCHAR_TO_UTF8(*J->Sequence.GetAssetPathString()));
		Info["map"] = std::string(TCHAR_TO_UTF8(*J->Map.GetAssetPathString()));
		Info["author"] = std::string(TCHAR_TO_UTF8(*J->Author));
		Info["job_name"] = std::string(TCHAR_TO_UTF8(*J->JobName));
		Info["comment"] = std::string(TCHAR_TO_UTF8(*J->Comment));
		Info["is_enabled"] = J->IsEnabled();
		Info["is_consumed"] = J->IsConsumed();
		Info["user_data"] = std::string(TCHAR_TO_UTF8(*J->UserData));
		Info["is_graph_config"] = J->IsUsingGraphConfiguration();
		UMoviePipelinePrimaryConfig* Config = J->GetConfiguration();
		UMoviePipelinePrimaryConfig* PresetOrigin = J->GetPresetOrigin();
		UMovieGraphConfig* GraphPreset = J->GetGraphPreset();
		Info["config_setting_count"] = Config ? Config->GetUserSettings().Num() : 0;
		Info["preset_origin"] = PresetOrigin ? std::string(TCHAR_TO_UTF8(*PresetOrigin->GetPathName())) : std::string("");
		Info["graph_preset"] = GraphPreset ? std::string(TCHAR_TO_UTF8(*GraphPreset->GetPathName())) : std::string("");
		return sol::make_object(L, Info);
	});

	// job:output_directory / job:evaluate (LuaBinding_MovieRenderGraph.cpp)
	NSAIMovieRenderGraph::ExtendJobHandle(Lua, JobHandle, WeakJob, Session);

	return JobHandle;
}

// ─── Binding ───

static void BindMovieRenderQueue(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace NSAIMovieRenderQueueShared;
	// ---- mrq_add_job(sequence_path) — add to queue without clearing ----
	Lua.set_function("mrq_add_job", [&Session](const std::string& SequencePath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_add_job -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_add_job -> a render is already in progress"));
			return sol::lua_nil;
		}

		FString SeqPath = NeoLuaStr::ToFString(SequencePath);
		if (!SeqPath.StartsWith(TEXT("/")))
			SeqPath = TEXT("/Game/") + SeqPath;

		ULevelSequence* Sequence = NeoLuaAsset::Resolve<ULevelSequence>(SeqPath);
		if (!Sequence)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_add_job -> sequence not found: %s"), *SeqPath));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue)
		{
			Session.Log(TEXT("[FAIL] mrq_add_job -> no queue available"));
			return sol::lua_nil;
		}

		UWorld* MapWorld = ResolveMRQDefaultMapWorld();
		if (!MapWorld)
		{
			Session.Log(TEXT("[FAIL] mrq_add_job -> no current world available for job map"));
			return sol::lua_nil;
		}

		UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		if (!Job)
		{
			Session.Log(TEXT("[FAIL] mrq_add_job -> failed to allocate job"));
			return sol::lua_nil;
		}

		Job->SetSequence(FSoftObjectPath(Sequence));
		Job->Map = FSoftObjectPath(MapWorld);
		Job->JobName = Job->Sequence.GetAssetName();

		sol::table JobHandle = BuildJobHandle(Lua, Job, Session);
		Session.Log(FString::Printf(TEXT("[OK] mrq_add_job -> job added for %s (queue now has %d jobs)"), *SeqPath, Queue->GetJobs().Num()));
		return sol::make_object(Lua, JobHandle);
	});

	// ---- mrq_allocate_job(sequence_path) — clears queue, adds one job ----
	Lua.set_function("mrq_allocate_job", [&Session](const std::string& SequencePath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_allocate_job -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_allocate_job -> a render is already in progress"));
			return sol::lua_nil;
		}

		FString SeqPath = NeoLuaStr::ToFString(SequencePath);
		if (!SeqPath.StartsWith(TEXT("/")))
			SeqPath = TEXT("/Game/") + SeqPath;

		ULevelSequence* Sequence = NeoLuaAsset::Resolve<ULevelSequence>(SeqPath);
		if (!Sequence)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_allocate_job -> sequence not found: %s"), *SeqPath));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue)
		{
			Session.Log(TEXT("[FAIL] mrq_allocate_job -> no queue available"));
			return sol::lua_nil;
		}

		UWorld* MapWorld = ResolveMRQDefaultMapWorld();
		if (!MapWorld)
		{
			Session.Log(TEXT("[FAIL] mrq_allocate_job -> no current world available for job map"));
			return sol::lua_nil;
		}

		Queue->DeleteAllJobs();

		UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		if (!Job)
		{
			Session.Log(TEXT("[FAIL] mrq_allocate_job -> failed to allocate job"));
			return sol::lua_nil;
		}

		Job->SetSequence(FSoftObjectPath(Sequence));
		Job->Map = FSoftObjectPath(MapWorld);
		Job->JobName = Job->Sequence.GetAssetName();

		sol::table JobHandle = BuildJobHandle(Lua, Job, Session);
		Session.Log(FString::Printf(TEXT("[OK] mrq_allocate_job -> job created for %s (queue cleared, 1 job)"), *SeqPath));
		return sol::make_object(Lua, JobHandle);
	});

	// ---- mrq_duplicate_job(index) ----
	Lua.set_function("mrq_duplicate_job", [&Session](int Index, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) { Session.Log(TEXT("[FAIL] mrq_duplicate_job -> subsystem not available")); return sol::lua_nil; }

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue) { Session.Log(TEXT("[FAIL] mrq_duplicate_job -> no queue")); return sol::lua_nil; }

		TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
		int32 Idx = Index - 1;
		if (Idx < 0 || Idx >= Jobs.Num())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_duplicate_job -> index %d out of range (1-%d)"), Index, Jobs.Num()));
			return sol::lua_nil;
		}

		UMoviePipelineExecutorJob* NewJob = Queue->DuplicateJob(Jobs[Idx]);
		if (!NewJob)
		{
			Session.Log(TEXT("[FAIL] mrq_duplicate_job -> duplication failed"));
			return sol::lua_nil;
		}

		sol::table JobHandle = BuildJobHandle(Lua, NewJob, Session);
		Session.Log(FString::Printf(TEXT("[OK] mrq_duplicate_job(%d) -> duplicated, queue now has %d jobs"), Index, Queue->GetJobs().Num()));
		return sol::make_object(Lua, JobHandle);
	});

	// ---- mrq_set_job_index(index, new_index) ----
	Lua.set_function("mrq_set_job_index", [&Session](int Index, int NewIndex, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) { Session.Log(TEXT("[FAIL] mrq_set_job_index -> subsystem not available")); return sol::lua_nil; }

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue) { Session.Log(TEXT("[FAIL] mrq_set_job_index -> no queue")); return sol::lua_nil; }

		TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
		int32 Idx = Index - 1;
		int32 NewIdx = NewIndex - 1;
		if (Idx < 0 || Idx >= Jobs.Num())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_set_job_index -> source index %d out of range (1-%d)"), Index, Jobs.Num()));
			return sol::lua_nil;
		}
		if (NewIdx < 0 || NewIdx >= Jobs.Num())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_set_job_index -> target index %d out of range (1-%d)"), NewIndex, Jobs.Num()));
			return sol::lua_nil;
		}

		Queue->SetJobIndex(Jobs[Idx], NewIdx);
		Session.Log(FString::Printf(TEXT("[OK] mrq_set_job_index -> moved job %d to %d"), Index, NewIndex));
		return sol::make_object(Lua, true);
	});

	// ---- mrq_render_job(job_handle) ----
	Lua.set_function("mrq_render_job", [&Session](sol::table JobHandle, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> a render is already in progress"));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue || Queue->GetJobs().Num() == 0)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> queue is empty, nothing to render"));
			return sol::lua_nil;
		}

		UMoviePipelineExecutorJob* JobToRender = ResolveMRQJobHandle(Queue, JobHandle);
		if (!JobToRender)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> supplied job handle is not in the current editor queue"));
			return sol::lua_nil;
		}

		TSubclassOf<UMoviePipelineExecutorBase> ExecutorClass = GetMRQEditorLocalExecutorClass();
		if (!ExecutorClass)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> Movie Render Pipeline default local executor is not configured"));
			return sol::lua_nil;
		}

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
		UMoviePipelineQueue* SingleJobQueue = NewObject<UMoviePipelineQueue>(Subsystem);
		SingleJobQueue->SetFlags(RF_Transient);
		UMoviePipelineExecutorJob* DuplicatedJob = SingleJobQueue->DuplicateJob(JobToRender);
		if (!DuplicatedJob || SingleJobQueue->GetJobs().Num() != 1)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> failed to duplicate supplied job into a transient queue"));
			return sol::lua_nil;
		}

		UMoviePipelineExecutorBase* Executor = Subsystem->RenderQueueInstanceWithExecutor(SingleJobQueue, ExecutorClass);
		if (!Executor)
		{
			Session.Log(TEXT("[FAIL] mrq_render_job -> failed to start render executor"));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] mrq_render_job -> render started with %s for job %s"), *ExecutorClass->GetName(), *JobToRender->JobName));
		return sol::make_object(Lua, true);
#else
		Session.Log(TEXT("[FAIL] mrq_render_job -> rendering one selected job requires UMoviePipelineQueueSubsystem::RenderQueueInstanceWithExecutor (UE 5.6 or newer)"));
		return sol::lua_nil;
#endif
	});

	// ---- mrq_render_queue() ----
	Lua.set_function("mrq_render_queue", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_render_queue -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_render_queue -> a render is already in progress"));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue || Queue->GetJobs().Num() == 0)
		{
			Session.Log(TEXT("[FAIL] mrq_render_queue -> queue is empty, nothing to render"));
			return sol::lua_nil;
		}

		TSubclassOf<UMoviePipelineExecutorBase> ExecutorClass = GetMRQEditorLocalExecutorClass();
		if (!ExecutorClass)
		{
			Session.Log(TEXT("[FAIL] mrq_render_queue -> Movie Render Pipeline default local executor is not configured"));
			return sol::lua_nil;
		}

		Subsystem->RenderQueueWithExecutor(ExecutorClass);
		Session.Log(FString::Printf(TEXT("[OK] mrq_render_queue -> started with %s (%d jobs)"), *ExecutorClass->GetName(), Queue->GetJobs().Num()));
		return sol::make_object(Lua, true);
	});

	// ---- mrq_is_rendering() ----
	Lua.set_function("mrq_is_rendering", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) return sol::make_object(Lua, false);
		return sol::make_object(Lua, Subsystem->IsRendering());
	});

	// ---- mrq_render_progress() ----
	Lua.set_function("mrq_render_progress", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_render_progress -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		bool bIsRendering = Subsystem->IsRendering();
		Result["is_rendering"] = bIsRendering;

		UMoviePipelineExecutorBase* Executor = Subsystem->GetActiveExecutor();
		if (Executor)
		{
			Result["progress"] = Executor->GetStatusProgress();
			Result["status_message"] = std::string(TCHAR_TO_UTF8(*Executor->GetStatusMessage()));
		}
		else
		{
			Result["progress"] = 0.0;
			Result["status_message"] = std::string("");
		}

		// Per-job progress from the queue
		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		sol::table JobsTable = Lua.create_table();
		if (Queue)
		{
			TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
			for (int32 i = 0; i < Jobs.Num(); ++i)
			{
				UMoviePipelineExecutorJob* Job = Jobs[i];
				if (!Job) continue;

				sol::table JobInfo = Lua.create_table();
				JobInfo["index"] = i + 1;
				JobInfo["progress"] = Job->GetStatusProgress();
				JobInfo["status_message"] = std::string(TCHAR_TO_UTF8(*Job->GetStatusMessage()));
				JobInfo["sequence"] = std::string(TCHAR_TO_UTF8(*Job->Sequence.GetAssetPathString()));

				// Per-shot progress from the executor's active pipeline (if linear executor)
				sol::table ShotsTable = Lua.create_table();
				if (Executor)
				{
					UMoviePipelineLinearExecutorBase* LinearExecutor = Cast<UMoviePipelineLinearExecutorBase>(Executor);
					if (LinearExecutor)
					{
						// ActiveMoviePipeline is protected (TObjectPtr<UMoviePipelineBase>) — read via reflection (MovieRenderQueueShared.h)
						UMoviePipelineBase* PipelineBase = GetActiveMoviePipeline(LinearExecutor);

						// Legacy pipeline (UMoviePipeline) — has per-shot data
						UMoviePipeline* Pipeline = Cast<UMoviePipeline>(PipelineBase);
						if (Pipeline && Pipeline->GetCurrentJob() == Job)
						{
							JobInfo["pipeline_type"] = std::string("legacy");
							const TArray<UMoviePipelineExecutorShot*>& Shots = Pipeline->GetActiveShotList();
							int32 CurrentShotIdx = Pipeline->GetCurrentShotIndex();
							JobInfo["current_shot_index"] = CurrentShotIdx + 1;
							JobInfo["total_shots"] = Shots.Num();
							JobInfo["pipeline_progress"] = UMoviePipelineBlueprintLibrary::GetCompletionPercentage(Pipeline);

							for (int32 s = 0; s < Shots.Num(); ++s)
							{
								UMoviePipelineExecutorShot* Shot = Shots[s];
								if (!Shot) continue;

								sol::table ShotInfo = Lua.create_table();
								FString ShotName = Shot->OuterName.IsEmpty() ? Shot->InnerName : (Shot->OuterName + TEXT(".") + Shot->InnerName);
								ShotInfo["name"] = std::string(TCHAR_TO_UTF8(*ShotName));
								ShotInfo["progress"] = Shot->GetStatusProgress();
								ShotInfo["status_message"] = std::string(TCHAR_TO_UTF8(*Shot->GetStatusMessage()));
								ShotInfo["is_current"] = (s == CurrentShotIdx);
								ShotsTable[s + 1] = ShotInfo;
							}
						}
						else if (PipelineBase && !Pipeline)
						{
							// Graph-based pipeline — progress through UMovieGraphBlueprintLibrary (same table as mrg_pipeline_status)
							JobInfo["pipeline_type"] = std::string("graph");
							if (UMovieGraphPipeline* GraphPipeline = Cast<UMovieGraphPipeline>(PipelineBase))
							{
								JobInfo["graph"] = NSAIMovieRenderGraph::BuildGraphPipelineStatus(Lua, GraphPipeline);
							}
						}
					}
				}
				JobInfo["shots"] = ShotsTable;
				JobsTable[i + 1] = JobInfo;
			}
		}
		Result["jobs"] = JobsTable;

		Session.Log(FString::Printf(TEXT("[OK] mrq_render_progress -> is_rendering=%s progress=%.1f%%"),
			bIsRendering ? TEXT("true") : TEXT("false"),
			Executor ? Executor->GetStatusProgress() * 100.0f : 0.0f));
		return sol::make_object(Lua, Result);
	});

	// ---- mrq_cancel_render(cancel_all?) ----
	Lua.set_function("mrq_cancel_render", [&Session](sol::optional<bool> CancelAllOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_cancel_render -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (!Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_cancel_render -> no render is in progress"));
			return sol::lua_nil;
		}

		UMoviePipelineExecutorBase* Executor = Subsystem->GetActiveExecutor();
		if (!Executor)
		{
			Session.Log(TEXT("[FAIL] mrq_cancel_render -> no active executor"));
			return sol::lua_nil;
		}

		bool bCancelAll = CancelAllOpt.value_or(true);
		if (bCancelAll)
		{
			Executor->CancelAllJobs();
			Session.Log(TEXT("[OK] mrq_cancel_render -> cancelled all jobs"));
		}
		else
		{
			Executor->CancelCurrentJob();
			Session.Log(TEXT("[OK] mrq_cancel_render -> cancelled current job"));
		}

		return sol::make_object(Lua, true);
	});

	// ---- mrq_delete_job(index) ----
	Lua.set_function("mrq_delete_job", [&Session](int Index, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) { Session.Log(TEXT("[FAIL] mrq_delete_job -> subsystem not available")); return sol::lua_nil; }
		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue) { Session.Log(TEXT("[FAIL] mrq_delete_job -> no queue")); return sol::lua_nil; }
		TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
		int32 Idx = Index - 1;
		if (Idx < 0 || Idx >= Jobs.Num())
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_delete_job -> index %d out of range (1-%d)"), Index, Jobs.Num()));
			return sol::lua_nil;
		}
		Queue->DeleteJob(Jobs[Idx]);
		Session.Log(FString::Printf(TEXT("[OK] mrq_delete_job(%d)"), Index));
		return sol::make_object(Lua, true);
	});

	// ---- mrq_delete_all_jobs() ----
	Lua.set_function("mrq_delete_all_jobs", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) { Session.Log(TEXT("[FAIL] mrq_delete_all_jobs -> subsystem not available")); return sol::lua_nil; }
		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue) { Session.Log(TEXT("[FAIL] mrq_delete_all_jobs -> no queue")); return sol::lua_nil; }
		int32 Count = Queue->GetJobs().Num();
		Queue->DeleteAllJobs();
		Session.Log(FString::Printf(TEXT("[OK] mrq_delete_all_jobs -> removed %d jobs"), Count));
		return sol::make_object(Lua, true);
	});

	// ---- mrq_list_settings(filter?) ----
	Lua.set_function("mrq_list_settings", [&Session](sol::optional<std::string> FilterOpt, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString Filter = NeoLuaStr::ToFStringOpt(FilterOpt);
		sol::table Result = Lua.create_table();
		int32 Idx = 1;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(UMoviePipelineSetting::StaticClass())) continue;
			if (It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated)) continue;
			FString Name = It->GetName();
			if (!Filter.IsEmpty() && !Name.Contains(Filter, ESearchCase::IgnoreCase)) continue;
			sol::table Entry = Lua.create_table();
			Entry["name"] = std::string(TCHAR_TO_UTF8(*Name));
			Entry["display_name"] = std::string(TCHAR_TO_UTF8(*It->GetDisplayNameText().ToString()));
			Result[Idx++] = Entry;
		}
		Session.Log(FString::Printf(TEXT("[OK] mrq_list_settings -> %d classes"), Idx - 1));
		return sol::make_object(Lua, Result);
	});

	// ---- mrq_get_queue() ----
	Lua.set_function("mrq_get_queue", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_get_queue -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue)
		{
			Session.Log(TEXT("[FAIL] mrq_get_queue -> no queue available"));
			return sol::lua_nil;
		}

		sol::table Result = Lua.create_table();
		sol::table Jobs = Lua.create_table();

		TArray<UMoviePipelineExecutorJob*> JobList = Queue->GetJobs();
		for (int32 i = 0; i < JobList.Num(); ++i)
		{
			UMoviePipelineExecutorJob* Job = JobList[i];
			if (!Job) continue;

			sol::table JobInfo = Lua.create_table();
			JobInfo["index"] = i + 1;
			JobInfo["sequence"] = std::string(TCHAR_TO_UTF8(*Job->Sequence.GetAssetPathString()));
			JobInfo["map"] = std::string(TCHAR_TO_UTF8(*Job->Map.GetAssetPathString()));
			JobInfo["author"] = std::string(TCHAR_TO_UTF8(*Job->Author));
			JobInfo["job_name"] = std::string(TCHAR_TO_UTF8(*Job->JobName));
			JobInfo["comment"] = std::string(TCHAR_TO_UTF8(*Job->Comment));
			JobInfo["is_enabled"] = Job->IsEnabled();
			JobInfo["is_consumed"] = Job->IsConsumed();
			JobInfo["user_data"] = std::string(TCHAR_TO_UTF8(*Job->UserData));
			JobInfo["is_graph_config"] = Job->IsUsingGraphConfiguration();

			// List settings on this job's config
			UMoviePipelineConfigBase* Config = Job->GetConfiguration();
			if (Config)
			{
				sol::table SettingsList = Lua.create_table();
				TArray<UMoviePipelineSetting*> Settings = Config->GetUserSettings();
				int32 SIdx = 1;
				for (UMoviePipelineSetting* Setting : Settings)
				{
					if (!Setting) continue;
					sol::table SE = Lua.create_table();
					SE["name"] = std::string(TCHAR_TO_UTF8(*Setting->GetClass()->GetName()));
					SE["is_enabled"] = Setting->IsEnabled();
					SettingsList[SIdx++] = SE;
				}
				JobInfo["settings"] = SettingsList;
			}

			Jobs[i + 1] = JobInfo;
		}

		Result["jobs"] = Jobs;
		Result["count"] = JobList.Num();
		Result["is_rendering"] = Subsystem->IsRendering();

		Session.Log(FString::Printf(TEXT("[OK] mrq_get_queue -> %d jobs"), JobList.Num()));
		return sol::make_object(Lua, Result);
	});

	// ---- mrq_get_job(index) ----
	Lua.set_function("mrq_get_job", [&Session](int Index, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_get_job -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* Queue = Subsystem->GetQueue();
		if (!Queue)
		{
			Session.Log(TEXT("[FAIL] mrq_get_job -> no queue available"));
			return sol::lua_nil;
		}

		const TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
		const int32 ZeroIndex = Index - 1;
		if (!Jobs.IsValidIndex(ZeroIndex) || !Jobs[ZeroIndex])
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_get_job -> index %d out of range (1-%d)"), Index, Jobs.Num()));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] mrq_get_job(%d)"), Index));
		sol::table JobHandle = BuildJobHandle(Lua, Jobs[ZeroIndex], Session);
		return sol::make_object(Lua, JobHandle);
	});

	// ---- mrq_open_config(asset_path) ----
	Lua.set_function("mrq_open_config", [&Session](const std::string& AssetPath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FullPath = NeoLuaStr::ToFString(AssetPath);
		if (!FullPath.StartsWith(TEXT("/")))
		{
			FullPath = TEXT("/Game/") + FullPath;
		}

		UMoviePipelinePrimaryConfig* Config = NeoLuaAsset::Resolve<UMoviePipelinePrimaryConfig>(FullPath);
		if (!Config)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_open_config -> config asset not found: %s"), *FullPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] mrq_open_config -> %s"), *FullPath));
		sol::table ConfigHandle = BuildConfigHandle(Lua, TWeakObjectPtr<UMoviePipelinePrimaryConfig>(Config), Session);
		return sol::make_object(Lua, ConfigHandle);
	});

	// ---- mrq_open_graph(asset_path) ----
	Lua.set_function("mrq_open_graph", [&Session](const std::string& AssetPath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);
		FString FullPath = NeoLuaStr::ToFString(AssetPath);
		if (!FullPath.StartsWith(TEXT("/")))
		{
			FullPath = TEXT("/Game/") + FullPath;
		}

		UMovieGraphConfig* Graph = NeoLuaAsset::Resolve<UMovieGraphConfig>(FullPath);
		if (!Graph)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_open_graph -> graph asset not found: %s"), *FullPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] mrq_open_graph -> %s"), *FullPath));
		sol::table GraphHandle = BuildGraphHandle(Lua, TWeakObjectPtr<UMovieGraphConfig>(Graph), Session);
		return sol::make_object(Lua, GraphHandle);
	});

	// ---- mrq_save_queue(asset_path) ----
	Lua.set_function("mrq_save_queue", [&Session](const std::string& AssetPath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_save_queue -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* CurrentQueue = Subsystem->GetQueue();
		if (!CurrentQueue)
		{
			Session.Log(TEXT("[FAIL] mrq_save_queue -> no queue available"));
			return sol::lua_nil;
		}

		if (CurrentQueue->GetJobs().Num() == 0)
		{
			Session.Log(TEXT("[FAIL] mrq_save_queue -> queue is empty, nothing to save"));
			return sol::lua_nil;
		}

		FString FullPath = NeoLuaStr::ToFString(AssetPath);
		if (!FullPath.StartsWith(TEXT("/")))
			FullPath = TEXT("/Game/") + FullPath;

		FString PackageName = FullPath;
		FString AssetName = FPackageName::GetLongPackageAssetName(FullPath);

		// Check for existing asset and warn
		FString ObjectPath = PackageName + TEXT(".") + AssetName;
		UObject* Existing = LoadObject<UObject>(nullptr, *ObjectPath);
		if (Existing)
		{
			Session.Log(FString::Printf(TEXT("[WARN] mrq_save_queue -> overwriting existing asset at '%s'"), *FullPath));
		}

		UPackage* Package = CreatePackage(*PackageName);
		if (!Package)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_save_queue -> cannot create package '%s'"), *PackageName));
			return sol::lua_nil;
		}
		Package->MarkAsFullyLoaded();
		if (!Session.EnsurePackageEditable(Package, TEXT("mrq_save_queue"), /*bForceRefresh=*/true))
		{
			return sol::make_object(Lua, false);
		}

		UMoviePipelineQueue* SavedQueue = DuplicateObject<UMoviePipelineQueue>(CurrentQueue, Package, *AssetName);
		if (!SavedQueue)
		{
			Session.Log(TEXT("[FAIL] mrq_save_queue -> failed to duplicate queue"));
			return sol::lua_nil;
		}

		SavedQueue->SetQueueOrigin(nullptr);
		SavedQueue->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		SavedQueue->MarkPackageDirty();

		FAssetRegistryModule::AssetCreated(SavedQueue);

		FString PackageFilename = FPackageName::LongPackageNameToFilename(PackageName,
			FPackageName::GetAssetPackageExtension());

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		FSavePackageResultStruct SaveResult = UPackage::Save(Package, SavedQueue, *PackageFilename, SaveArgs);

		if (SaveResult.Result != ESavePackageResult::Success)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_save_queue -> save failed for '%s'"), *FullPath));
			return sol::lua_nil;
		}

		Session.Log(FString::Printf(TEXT("[OK] mrq_save_queue -> saved %d jobs to '%s'"),
			CurrentQueue->GetJobs().Num(), *FullPath));
		return sol::make_object(Lua, true);
	});

	// ---- mrq_load_queue(asset_path) ----
	Lua.set_function("mrq_load_queue", [&Session](const std::string& AssetPath, sol::this_state S) -> sol::object
	{
		sol::state_view Lua(S);

		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			Session.Log(TEXT("[FAIL] mrq_load_queue -> Movie Pipeline subsystem not available"));
			return sol::lua_nil;
		}

		if (Subsystem->IsRendering())
		{
			Session.Log(TEXT("[FAIL] mrq_load_queue -> a render is already in progress"));
			return sol::lua_nil;
		}

		FString FullPath = NeoLuaStr::ToFString(AssetPath);
		if (!FullPath.StartsWith(TEXT("/")))
			FullPath = TEXT("/Game/") + FullPath;

		UMoviePipelineQueue* LoadedQueue = NeoLuaAsset::Resolve<UMoviePipelineQueue>(FullPath);
		if (!LoadedQueue)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] mrq_load_queue -> queue asset not found: %s"), *FullPath));
			return sol::lua_nil;
		}

		UMoviePipelineQueue* CurrentQueue = Subsystem->GetQueue();
		if (!CurrentQueue)
		{
			Session.Log(TEXT("[FAIL] mrq_load_queue -> no current queue available"));
			return sol::lua_nil;
		}

	#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		UMoviePipelineQueue* Result = CurrentQueue->CopyFrom(LoadedQueue);
		if (!Result)
		{
			Session.Log(TEXT("[FAIL] mrq_load_queue -> CopyFrom failed"));
			return sol::lua_nil;
		}
#else
		CurrentQueue->CopyFrom(LoadedQueue);
#endif

		Session.Log(FString::Printf(TEXT("[OK] mrq_load_queue -> loaded %d jobs from '%s'"),
			CurrentQueue->GetJobs().Num(), *FullPath));
		return sol::make_object(Lua, true);
	});
}

namespace NSAIMovieRenderPipelineExtension
{
	const TArray<FLuaFunctionDoc>& GetMovieRenderPipelineLuaDocs()
	{
		return MovieRenderQueueDocs;
	}

	void BindMovieRenderPipelineLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindMovieRenderQueue(Lua, Session);
	}
}

#endif
