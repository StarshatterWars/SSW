#ifndef WITH_NSAI_INTERCHANGE_INTEGRATION
#define WITH_NSAI_INTERCHANGE_INTEGRATION 0
#endif
#if WITH_NSAI_INTERCHANGE_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// interchange_plan_import(source_path, opts?) -> {ok, translator, node_count, factory_nodes, messages, engine_version}
//
// Translate-only dry run. Mirrors the engine's own sequencing without creating assets:
//   FScopedTranslator(SourceData)                     InterchangeManager.h:96-105 / InterchangeManager.cpp:167-181
//   Translator->SetResultsContainer(); Translate()    Tasks/InterchangeTaskTranslator.cpp:41,56
//   Pipeline->ContentImportPath / AdjustSettingsForContext(AssetImport) / DestinationName
//                                                     InterchangeManager.cpp:2005-2024
//   Pipeline->SetResultsContainer(); ScriptedExecutePipeline()
//                                                     InterchangePipelineBase.h:474,255; GenericAssetsPipeline.cpp:1250 ensure(Results)
// The generic mesh pipeline's pre-import stage emits the mesh factory nodes and LodData
// nodes into the transient container (InterchangeGenericMeshPipeline.cpp:434-464); those
// are summarized by NSAIInterchange::SummarizeMeshFactoryNodes. No factory runs, so
// nothing is created under /Game and no package is dirtied.

#include "InterchangeExtensionBinding.h"
#include "InterchangeMeshOptions.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "InterchangeManager.h"
#include "InterchangeSourceData.h"
#include "InterchangeTranslatorBase.h"
#include "InterchangePipelineBase.h"
#include "InterchangeResultsContainer.h"
#include "InterchangeResult.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	sol::table PlanFailure(sol::state_view& Lua, FLuaSessionData& Session, const FString& Error)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] interchange_plan_import -> %s"), *Error));
		sol::table R = Lua.create_table();
		R["ok"] = false;
		R["error"] = TCHAR_TO_UTF8(*Error);
		R["factory_nodes"] = Lua.create_table();
		R["messages"] = Lua.create_table();
		R["engine_version"] = TCHAR_TO_UTF8(*FEngineVersion::Current().ToString(EVersionComponent::Patch));
		return R;
	}

	const char* ResultTypeToString(EInterchangeResultType Type)
	{
		switch (Type)
		{
		case EInterchangeResultType::Warning: return "warning";
		case EInterchangeResultType::Error:   return "error";
		default:                              return "success";
		}
	}
}

namespace NSAIInterchangeExtension
{

void BindInterchangePlanLua(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("interchange_plan_import", [&Session](
		const std::string& SourcePath,
		sol::optional<sol::table> OptsOpt,
		sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);

		const FString FullPath = FPaths::ConvertRelativePathToFull(NeoLuaStr::ToFString(SourcePath));
		if (!FPaths::FileExists(FullPath))
		{
			return PlanFailure(LuaView, Session, FString::Printf(TEXT("source file not found: %s. Pass an absolute disk path (engine fixtures live under engine_dir() .. 'Content/FbxEditorAutomation/')."), *FullPath));
		}
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("InterchangeImport")) || !UInterchangeManager::IsInterchangeImportEnabled())
		{
			return PlanFailure(LuaView, Session, TEXT("unsupported: Interchange import is disabled or the InterchangeImport module is not loaded. Enable the Interchange plugin and restart the editor."));
		}
		if (UInterchangeManager::IsImporting())
		{
			// FBX translation is not thread safe (InterchangeManager.cpp non-parallel lock);
			// never overlap a live import with a dry-run translation.
			return PlanFailure(LuaView, Session, TEXT("an Interchange import is currently running; wait for it to finish, then retry the plan."));
		}

		// Validate options before any engine object is created.
		NSAIInterchange::FMeshImportOptions MeshOptions;
		FString OptionError;
		if (OptsOpt.has_value() && !NSAIInterchange::ParseAndStageMeshOptions(OptsOpt.value(), MeshOptions, OptionError))
		{
			return PlanFailure(LuaView, Session, OptionError);
		}

		UInterchangeManager& Manager = UInterchangeManager::GetInterchangeManager();

		TStrongObjectPtr<UInterchangeSourceData> SourceData(NewObject<UInterchangeSourceData>(GetTransientPackage()));
		SourceData->SetFilename(FullPath);

		if (!Manager.CanTranslateSourceData(SourceData.Get()))
		{
			return PlanFailure(LuaView, Session, FString::Printf(TEXT("no Interchange translator accepts '%s'. Check get_supported_formats()."), *FPaths::GetCleanFilename(FullPath)));
		}

		UE::Interchange::FScopedTranslator ScopedTranslator(SourceData.Get());
		UInterchangeTranslatorBase* Translator = ScopedTranslator.GetTranslator();
		if (!Translator)
		{
			return PlanFailure(LuaView, Session, FString::Printf(TEXT("could not instantiate a translator for '%s'."), *FPaths::GetCleanFilename(FullPath)));
		}

		TStrongObjectPtr<UInterchangeResultsContainer> Results(NewObject<UInterchangeResultsContainer>(GetTransientPackage()));
		TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage()));

		// 1. Translate (engine recipe: SetResultsContainer, then Translate).
		Translator->SetResultsContainer(Results.Get());
		const bool bTranslated = Translator->Translate(*Container.Get());

		sol::table R = LuaView.create_table();
		R["source"] = TCHAR_TO_UTF8(*FullPath);
		R["translator"] = TCHAR_TO_UTF8(*Translator->GetClass()->GetName());
		R["translated"] = bTranslated;
		R["engine_version"] = TCHAR_TO_UTF8(*FEngineVersion::Current().ToString(EVersionComponent::Patch));

		if (!bTranslated)
		{
			Translator->ImportFinish();
			R["ok"] = false;
			R["error"] = "translator returned false (see messages)";
			R["factory_nodes"] = LuaView.create_table();
		}
		else
		{
			// 2. Pipeline pre-import stage on the transient container.
			TStrongObjectPtr<UInterchangeGenericAssetsPipeline> Pipeline(
				CreateConfiguredPipeline(OptsOpt.has_value() ? &OptsOpt.value() : nullptr, MeshOptions, Session));

			const FString ContentPath = TEXT("/Game/_NeoStackInterchangePlan");
			Pipeline->SetResultsContainer(Results.Get());
			Pipeline->ContentImportPath = ContentPath;
			FInterchangePipelineContextParams ContextParams;
			ContextParams.ContextType = EInterchangePipelineContext::AssetImport;
			ContextParams.BaseNodeContainer = Container.Get();
			Pipeline->AdjustSettingsForContext(ContextParams);
			Pipeline->DestinationName.Reset();

			TArray<UInterchangeSourceData*> SourceDatas;
			SourceDatas.Add(SourceData.Get());
			Pipeline->ScriptedExecutePipeline(Container.Get(), SourceDatas, ContentPath);

			// 3. Summarize.
			int32 MeshFactoryNodeCount = 0;
			R["factory_nodes"] = NSAIInterchange::SummarizeMeshFactoryNodes(Container.Get(), LuaView, &MeshFactoryNodeCount);
			R["mesh_factory_node_count"] = MeshFactoryNodeCount;

			TArray<FString> AllNodeIds;
			Container->GetNodes(UInterchangeBaseNode::StaticClass(), AllNodeIds);
			R["node_count"] = AllNodeIds.Num();

			Translator->ImportFinish();
			R["ok"] = true;
		}

		// Messages from translator + pipeline.
		sol::table Messages = LuaView.create_table();
		int32 MessageCount = 0;
		int32 ErrorCount = 0;
		for (UInterchangeResult* Item : Results->GetResults())
		{
			if (!Item)
			{
				continue;
			}
			sol::table Entry = LuaView.create_table();
			Entry["type"] = ResultTypeToString(Item->GetResultType());
			Entry["text"] = TCHAR_TO_UTF8(*Item->GetText().ToString());
			Entry["class"] = TCHAR_TO_UTF8(*Item->GetClass()->GetName());
			if (Item->GetResultType() == EInterchangeResultType::Error)
			{
				++ErrorCount;
			}
			Messages[++MessageCount] = Entry;
		}
		R["messages"] = Messages;
		R["error_count"] = ErrorCount;

		if (OptsOpt.has_value())
		{
			R["importer"] = TCHAR_TO_UTF8(NSAIInterchange::ImporterToString(MeshOptions.Importer));
		}

		Session.Log(FString::Printf(TEXT("[%s] interchange_plan_import(\"%s\") -> translator=%s, translated=%s, messages=%d"),
			bTranslated ? TEXT("OK") : TEXT("FAIL"),
			*FPaths::GetCleanFilename(FullPath),
			*Translator->GetClass()->GetName(),
			bTranslated ? TEXT("true") : TEXT("false"),
			MessageCount));

		return R;
	});
}

} // namespace NSAIInterchangeExtension

#endif
