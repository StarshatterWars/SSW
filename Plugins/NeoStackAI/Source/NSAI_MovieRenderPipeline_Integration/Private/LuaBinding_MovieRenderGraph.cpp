#ifndef WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#define WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION 0
#endif
#if WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// Movie Render Graph (MRG) verbs. Adds graph evaluation,
// output-setting / resolution queries, variable values, node property writes,
// branch / tag lookups and live graph-pipeline status + graceful shutdown on
// top of the existing mrq_* queue/graph CRUD in LuaBinding_MovieRenderQueue.cpp.
//
// Engine surfaces (UE 5.8 paths, relative to Engine/Plugins/MovieScene/MovieRenderPipeline/Source/MovieRenderPipelineCore/Public):
//   Graph/MovieGraphBlueprintLibrary.h:32-298   UMovieGraphBlueprintLibrary (frame rate, resolve, resolution, pipeline queries)
//   Graph/MovieGraphConfig.h:890-893            CreateFlattenedGraph / FindOverridePropertyForRealProperty
//   Graph/MovieGraphConfig.h:743-816            GetBranchNames / GetNodesForBranch / GetNodesForTag
//   Graph/MovieGraphConfig.h:703-726            InsertBefore / InsertAfter (5.8) / RemoveNode
//   Graph/MovieGraphValueContainer.h:82,158     GetValueSerializedString / SetValueSerializedString (UMovieGraphVariable derives from it, MovieGraphConfig.h:27)
//   Graph/MovieGraphNamedResolution.h:11-59     FMovieGraphNamedResolution
//   Graph/MovieGraphProjectSettings.h:42-43     UMovieGraphProjectSettings::DefaultNamedResolutions
//   ../MoviePipelineBase.h:28-30, 52, 58        RequestShutdown / IsShutdownRequested / GetPipelineState
//
// Version gates:
//   GetDesiredOutputResolution/GetOverscannedResolution/GetBackbufferResolution/GetOverscanCropRectangle  5.6+
//   GetNodesForBranch / GetNodesForTag                                                                    5.6+
//   FMovieGraphSequencePlaybackRangeBound (CustomPlaybackRangeStart/End)                                  5.6+
//   ResolveFormatArguments, UMovieGraphEvaluatedConfig::GetVariableStringValueByName/GetEvaluatedGraphs   5.7+
//
// UMovieGraphEvaluatedConfig is UCLASS(MinimalAPI) (MovieGraphConfig.h:455-456);
// GetVariableStringValueByName (:577) and GetEvaluatedGraphs (:584) are
// BlueprintCallable but carry no MOVIERENDERPIPELINECORE_API export, so they
// are invoked through ProcessEvent (Lua/LuaReflectionInvoke.h) rather than
// linked directly. Missing functions (5.5/5.6) degrade to graph defaults.
//   InsertBefore / InsertAfter, TryResolveOutputDirectoryFromJob, GetCurrentPlayWorld                     5.8+

#include "MovieRenderGraphBinding.h"
#include "MovieRenderQueueShared.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaStr.h"
#include "Lua/LuaOwnedTransaction.h"
#include "Lua/LuaReflectionInvoke.h"
#include <sol/sol.hpp>

#include "Misc/EngineVersionComparison.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Engine/Engine.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Misc/Timecode.h"
#include "Misc/DateTime.h"
#include "Misc/Timespan.h"
#include "CineCameraComponent.h"

#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineBase.h"
#include "MoviePipelineEditorBlueprintLibrary.h"
#include "MovieRenderPipelineDataTypes.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/MovieGraphBlueprintLibrary.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/MovieGraphFilenameResolveParams.h"
#include "Graph/MovieGraphNamedResolution.h"
#include "Graph/MovieGraphProjectSettings.h"
#include "Graph/MovieGraphValueContainer.h"
#include "Graph/MovieGraphCommon.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphFileOutputNode.h"

#define NSAI_MRG_HAS_RESOLUTION_QUERIES   (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_NODE_SEARCH          (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_PLAYBACK_RANGE_BOUND (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_FORMAT_ARGUMENTS     (!UE_VERSION_OLDER_THAN(5, 7, 0))
#define NSAI_MRG_HAS_EVALUATED_VARIABLES  (!UE_VERSION_OLDER_THAN(5, 7, 0))
#define NSAI_MRG_HAS_INSERT_NODES         (!UE_VERSION_OLDER_THAN(5, 8, 0))
#define NSAI_MRG_HAS_TRY_RESOLVE_OUTPUT   (!UE_VERSION_OLDER_THAN(5, 8, 0))
// UMovieGraphGlobalOutputSettingNode::AdaptResolution, UMovieGraphConfig::GetBranchNames and
// UMovieGraphConfig::GetVariableByName arrived in 5.6; EMovieGraphValueType::Int8/Int16/UInt16 in 5.8.
#define NSAI_MRG_HAS_ADAPT_RESOLUTION     (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_GRAPH_BRANCH_NAMES   (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_VARIABLE_BY_NAME     (!UE_VERSION_OLDER_THAN(5, 6, 0))
#define NSAI_MRG_HAS_SMALL_INT_TYPES      (!UE_VERSION_OLDER_THAN(5, 8, 0))

#define LOCTEXT_NAMESPACE "NeoStackMovieRenderGraph"

// ─── Documentation ───

static TArray<FLuaFunctionDoc> MovieRenderGraphDocs = {
	{ TEXT("mrg_support()"), TEXT("Capability probe: plugin/engine availability and which MRG features this engine version exposes"), TEXT("{ok, available, plugin_enabled, engine_version, reason, features}") },
	{ TEXT("mrg_named_resolutions()"), TEXT("List the project's named resolution profiles (UMovieGraphProjectSettings::DefaultNamedResolutions) plus the default profile name"), TEXT("{items={{profile,width,height,description}}, count, default_profile}") },
	{ TEXT("mrg_named_resolution(profile_or_size)"), TEXT("Resolve a profile name (\"1080p (FHD)\") or {width=,height=} into a named resolution; unknown names return valid=false instead of throwing"), TEXT("{profile,width,height,valid} or {ok=false,error}") },
	{ TEXT("mrg_resolve_format(format_string, opts?)"), TEXT("Resolve MRG {tokens} in a format string. opts: graph=asset_path, job=queue_index, shot_index, root_frame, shot_frame, version, zero_pad, frame_offset, file_name_override, ensure_absolute, as_path (default true)"), TEXT("{resolved, arguments, metadata, warning?}") },
	{ TEXT("mrg_resolve_version(opts)"), TEXT("UMovieGraphBlueprintLibrary::ResolveVersionNumber — explicit version on the output node or next/highest version found in the output directory (needs opts.graph); -1 when unresolved"), TEXT("{version, ok}") },
	{ TEXT("mrg_pipeline_status()"), TEXT("Live Movie Render Graph pipeline progress (state, frames, segments, work metrics, timecodes, camera) through the active executor; active=false when idle or when the pipeline is legacy (use mrq_render_progress)"), TEXT("table") },
	{ TEXT("mrg_request_shutdown(opts?)"), TEXT("Graceful UMoviePipelineBase::RequestShutdown on the active pipeline (flushes completed work); opts.error=true marks it an error stop. Refuses when nothing is rendering"), TEXT("true or {ok=false,error}") },
	{ TEXT("graph:evaluate(opts?)"), TEXT("CreateFlattenedGraph with a queue job (opts.job=index) or a transient job; returns branches, Globals output settings, resolution (5.6+), variables and evaluated graphs. opts: job, shot_index, overscan (0..1), aspect_ratio"), TEXT("{branches, output, variables, variables_source, evaluated_graphs, file_outputs} or {ok=false,error}") },
	{ TEXT("graph:output_settings(opts?)"), TEXT("Convenience: the output table of graph:evaluate (Globals-branch UMovieGraphGlobalOutputSettingNode)"), TEXT("table") },
	{ TEXT("graph:resolution(opts?)"), TEXT("Desired / overscanned / backbuffer resolution and overscan crop rectangle (UE 5.6+; unsupported error on 5.5)"), TEXT("{desired,overscanned,backbuffer,crop_rect} or {ok=false,error}") },
	{ TEXT("graph:output_directory()"), TEXT("UMovieGraphConfig::GetOutputDirectory without evaluation (walks Globals branch and subgraphs)"), TEXT("string") },
	{ TEXT("graph:branches()"), TEXT("Branch names on the Output node (Globals plus render layers)"), TEXT("{string...}") },
	{ TEXT("graph:nodes_for_branch(branch, class?, exact?)"), TEXT("Nodes upstream of a branch (UMovieGraphConfig::GetNodesForBranch, 5.6+); class defaults to MovieGraphSettingNode"), TEXT("{node_info...} or {ok=false,error}") },
	{ TEXT("graph:nodes_for_tag(tag, class?, branch?)"), TEXT("Nodes carrying a case-sensitive script tag (UMovieGraphConfig::GetNodesForTag, 5.6+)"), TEXT("{node_info...} or {ok=false,error}") },
	{ TEXT("graph:get_node_property(node_id, name)"), TEXT("Reflected export-text read of a node property (e.g. OutputResolution, OutputDirectory, OutputFrameRate)"), TEXT("string or nil") },
	{ TEXT("graph:set_node_property(node_id, name, value)"), TEXT("Validate-then-write a node property from a string (export text), number, bool or table; flips the matching bOverride_* flag; one transaction"), TEXT("true or {ok=false,error}") },
	{ TEXT("graph:get_variable(name)"), TEXT("Variable metadata and serialized default value"), TEXT("{name,category,description,is_global,type,container_type,value} or nil") },
	{ TEXT("graph:set_variable(name, value)"), TEXT("Set a user variable's default value (validated against its type; global variables and unknown names are refused)"), TEXT("true or {ok=false,error}") },
	{ TEXT("graph:remove_node(node_id)"), TEXT("UMovieGraphConfig::RemoveNode (disconnects edges) in one transaction"), TEXT("true or {ok=false,error}") },
	{ TEXT("graph:insert_before(node_id, class, pin?)"), TEXT("Create a node upstream of node_id on the given input pin (UE 5.8+)"), TEXT("node_info or {ok=false,error}") },
	{ TEXT("graph:insert_after(node_id, class, pin?)"), TEXT("Create a node downstream of node_id on the given output pin (UE 5.8+). Setting nodes have one unlabelled branch pin per side: omit pin (or pass \"\"), a name such as \"Globals\" maps onto that single pin; named pins only exist on the Input/Output nodes"), TEXT("node_info or {ok=false,error}") },
	{ TEXT("job:output_directory()"), TEXT("Resolve the job's output directory (UMoviePipelineEditorBlueprintLibrary::TryResolveOutputDirectoryFromJob on 5.8, ResolveOutputDirectoryFromJob before)"), TEXT("{path, error?}") },
	{ TEXT("job:evaluate(shot_index?)"), TEXT("graph:evaluate using the job's graph preset and the job's own variable assignments"), TEXT("table or {ok=false,error}") },
};

// ─── Small helpers ───

namespace
{
	// 5.5 lacks UMovieGraphConfig::GetBranchNames(); it is the output members' names (MovieGraphConfig.cpp, 5.6).
	TArray<FName> GraphBranchNames(const UMovieGraphConfig* Graph)
	{
#if NSAI_MRG_HAS_GRAPH_BRANCH_NAMES
		return Graph->GetBranchNames();
#else
		TArray<FName> Names;
		for (const UMovieGraphOutput* Output : Graph->GetOutputs())
		{
			if (Output) Names.AddUnique(FName(Output->GetMemberName()));
		}
		return Names;
#endif
	}

	// 5.5 lacks UMovieGraphConfig::GetVariableByName(); 5.6 searches GetVariables(true) by member name.
	UMovieGraphVariable* GraphVariableByName(const UMovieGraphConfig* Graph, const FString& Name)
	{
#if NSAI_MRG_HAS_VARIABLE_BY_NAME
		return Graph->GetVariableByName(Name);
#else
		for (UMovieGraphVariable* Variable : Graph->GetVariables(/*bIncludeGlobal*/ true))
		{
			if (Variable && Variable->GetMemberName() == Name) return Variable;
		}
		return nullptr;
#endif
	}

	std::string ToStd(const FString& S) { return NeoLuaStr::ToStdString(S); }

	sol::object MRGFail(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = ToStd(Error);
		return sol::make_object(Lua, T);
	}

	// UMovieGraphEvaluatedConfig::GetVariableStringValueByName (MovieGraphConfig.h:577) is not
	// exported (class is MinimalAPI, :455). Call the BlueprintCallable thunk by reflection.
	// Returns true only when the function exists on this engine and the variable was found.
	bool GetEvaluatedVariableString(UMovieGraphEvaluatedConfig* Evaluated, const FString& VariableName, const FString& DefaultValue, FString& OutValue)
	{
		if (!Evaluated) return false;
		FString Error;
		const NeoLuaReflection::FParamSpec Expected[] = {
			{ FName(TEXT("InVariableName")), FStrProperty::StaticClass() },
			{ FName(TEXT("InDefaultValue")), FStrProperty::StaticClass() },
			{ FName(TEXT("OutVariableValue")), FStrProperty::StaticClass() },
			{ NeoLuaReflection::ReturnValueName(), FBoolProperty::StaticClass() } };
		UFunction* Function = NeoLuaReflection::FindMemberFunctionChecked(Evaluated, FName(TEXT("GetVariableStringValueByName")), Expected, TEXT("MovieRenderGraph"), Error);
		if (!Function) return false;
		NeoLuaReflection::FInvocation Call(Evaluated, Function);
		if (!Call.IsValid()
			|| !Call.SetString(FName(TEXT("InVariableName")), VariableName, Error)
			|| !Call.SetString(FName(TEXT("InDefaultValue")), DefaultValue, Error))
		{
			return false;
		}
		Call.Invoke();
		bool bFound = false;
		if (!Call.GetBool(NeoLuaReflection::ReturnValueName(), bFound, Error) || !bFound) return false;
		return Call.GetString(FName(TEXT("OutVariableValue")), OutValue, Error);
	}

	// Whether this engine's UMovieGraphEvaluatedConfig exposes evaluated variable values (5.7+).
	bool HasEvaluatedVariableQuery(UMovieGraphEvaluatedConfig* Evaluated)
	{
		return Evaluated && Evaluated->FindFunction(FName(TEXT("GetVariableStringValueByName"))) != nullptr;
	}

	// UMovieGraphEvaluatedConfig::GetEvaluatedGraphs (MovieGraphConfig.h:584) is not exported either;
	// read the TArray<UMovieGraphConfig*> return value out of the ProcessEvent parameter block.
	TArray<UMovieGraphConfig*> GetEvaluatedGraphList(UMovieGraphEvaluatedConfig* Evaluated)
	{
		TArray<UMovieGraphConfig*> Out;
		if (!Evaluated) return Out;
		FString Error;
		const NeoLuaReflection::FParamSpec Expected[] = {
			{ NeoLuaReflection::ReturnValueName(), FArrayProperty::StaticClass() } };
		UFunction* Function = NeoLuaReflection::FindMemberFunctionChecked(Evaluated, FName(TEXT("GetEvaluatedGraphs")), Expected, TEXT("MovieRenderGraph"), Error);
		if (!Function) return Out;
		const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Function->FindPropertyByName(NeoLuaReflection::ReturnValueName()));
		const FObjectPropertyBase* Inner = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (!Inner) return Out;
		NeoLuaReflection::FInvocation Call(Evaluated, Function);
		if (!Call.IsValid()) return Out;
		Call.Invoke();
		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Call.Memory()));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			if (UMovieGraphConfig* GraphConfig = Cast<UMovieGraphConfig>(Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index))))
			{
				Out.Add(GraphConfig);
			}
		}
		return Out;
	}

	sol::object MRGUnsupported(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const TCHAR* MinVersion, const TCHAR* What)
	{
		const FString Error = FString::Printf(TEXT("unsupported: %s needs UE %s+ (this editor is %d.%d)"), What, MinVersion, ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION);
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["supported"] = false;
		T["min_version"] = ToStd(MinVersion);
		T["error"] = ToStd(Error);
		return sol::make_object(Lua, T);
	}

	sol::table PointTable(sol::state_view& Lua, const FIntPoint& P)
	{
		sol::table T = Lua.create_table();
		T["width"] = P.X;
		T["height"] = P.Y;
		return T;
	}

	sol::table NamedResolutionTable(sol::state_view& Lua, const FMovieGraphNamedResolution& R, bool bValid)
	{
		sol::table T = Lua.create_table();
		T["profile"] = ToStd(R.ProfileName.ToString());
		T["width"] = R.Resolution.X;
		T["height"] = R.Resolution.Y;
		T["description"] = ToStd(R.Description);
		T["valid"] = bValid;
		return T;
	}

	// Never Cancel() a transaction we did not open - FNeoOwnedScopedTransaction (Lua/LuaOwnedTransaction.h).
	using FMRGOwnedTransaction = FNeoOwnedScopedTransaction;

	// Evaluation context: keeps the transient job/queue and the evaluated config alive for the duration of a verb.
	struct FMRGEvaluation
	{
		TStrongObjectPtr<UMoviePipelineQueue> TransientQueue;
		TStrongObjectPtr<UMovieGraphEvaluatedConfig> Evaluated;
		UMoviePipelineExecutorJob* Job = nullptr;
		FString Error;
	};

	UMoviePipelineExecutorJob* ResolveQueueJobByIndex(int32 OneBasedIndex, FString& OutError)
	{
		using namespace NSAIMovieRenderQueueShared;
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		UMoviePipelineQueue* Queue = Subsystem ? Subsystem->GetQueue() : nullptr;
		if (!Queue)
		{
			OutError = TEXT("Movie Pipeline queue subsystem not available");
			return nullptr;
		}
		const TArray<UMoviePipelineExecutorJob*> Jobs = Queue->GetJobs();
		const int32 Idx = OneBasedIndex - 1;
		if (!Jobs.IsValidIndex(Idx) || !Jobs[Idx])
		{
			OutError = FString::Printf(TEXT("job index %d out of range (1-%d)"), OneBasedIndex, Jobs.Num());
			return nullptr;
		}
		return Jobs[Idx];
	}

	/**
	 * Flatten Graph. When Job is null a transient UMoviePipelineExecutorJob inside a transient
	 * UMoviePipelineQueue is used so every Job dereference in the engine (global variables,
	 * filename tokens) has an object. Nothing is retained after the verb returns.
	 */
	bool EvaluateGraph(UMovieGraphConfig* Graph, UMoviePipelineExecutorJob* Job, int32 ShotIndex, FMRGEvaluation& Out)
	{
		if (!Graph)
		{
			Out.Error = TEXT("graph no longer valid");
			return false;
		}
		if (!Job)
		{
			UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage(), NAME_None, RF_Transient);
			Out.TransientQueue.Reset(Queue);
			Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
			if (!Job)
			{
				Out.Error = TEXT("could not allocate a transient job for evaluation");
				return false;
			}
			Job->SetGraphPreset(Graph, /*bUpdateVariableAssignments=*/true);
		}
		Out.Job = Job;

		FMovieGraphTraversalContext Context;
		Context.ShotIndex = FMath::Max(0, ShotIndex);
		Context.ShotCount = 1;
		Context.Job = Job;
		Context.Shot = nullptr;
		Context.RootGraph = Graph;

		FString Error;
		UMovieGraphEvaluatedConfig* Evaluated = Graph->CreateFlattenedGraph(Context, Error);
		if (!Evaluated)
		{
			Out.Error = Error.IsEmpty() ? TEXT("CreateFlattenedGraph returned nullptr") : Error;
			return false;
		}
		Out.Evaluated.Reset(Evaluated);
		return true;
	}

	sol::table BuildOutputSettingsTable(sol::state_view& Lua, UMovieGraphEvaluatedConfig* Evaluated, UMovieGraphConfig* Graph, float Overscan, float AspectRatio)
	{
		sol::table Out = Lua.create_table();
		UMovieGraphGlobalOutputSettingNode* Setting = Evaluated
			? Evaluated->GetSettingForBranch<UMovieGraphGlobalOutputSettingNode>(UMovieGraphNode::GlobalsPinName, /*bIncludeCDOs=*/true)
			: nullptr;
		if (!Setting)
		{
			Out["ok"] = false;
			Out["error"] = std::string("no Globals output setting node in the evaluated graph");
			return Out;
		}

		Out["is_cdo"] = Setting->HasAnyFlags(RF_ClassDefaultObject);
		Out["directory"] = ToStd(Setting->OutputDirectory.Path);
		Out["directory_overridden"] = Setting->bOverride_OutputDirectory != 0;

		FString GraphDirectory;
		if (Graph)
		{
			Graph->GetOutputDirectory(GraphDirectory);
		}
		Out["graph_output_directory"] = ToStd(GraphDirectory);

		Out["resolution"] = NamedResolutionTable(Lua, Setting->OutputResolution, Setting->OutputResolution.IsValid());
		Out["resolution_overridden"] = Setting->bOverride_OutputResolution != 0;
#if NSAI_MRG_HAS_ADAPT_RESOLUTION
		Out["adapt_resolution"] = ToStd(NeoLuaEnum::ToString(Setting->AdaptResolution));
#endif

		const FFrameRate DefaultRate(24, 1);
		const FFrameRate Effective = UMovieGraphBlueprintLibrary::GetEffectiveFrameRate(Setting, DefaultRate);
		sol::table FrameRate = Lua.create_table();
		FrameRate["numerator"] = Effective.Numerator;
		FrameRate["denominator"] = Effective.Denominator;
		FrameRate["overridden"] = Setting->bOverride_OutputFrameRate != 0;
		FrameRate["default_used"] = Setting->bOverride_OutputFrameRate == 0;
		Out["frame_rate"] = FrameRate;

		Out["overwrite_existing"] = Setting->bOverwriteExistingOutput;
		Out["zero_pad"] = Setting->ZeroPadFrameNumbers;
		Out["frame_offset"] = Setting->FrameNumberOffset;
		Out["handle_frames"] = Setting->HandleFrameCount;
		Out["flush_disk_writes_per_shot"] = Setting->bFlushDiskWritesPerShot;

		sol::table Versioning = Lua.create_table();
		Versioning["auto"] = Setting->VersioningSettings.bAutoVersioning;
		Versioning["number"] = Setting->VersioningSettings.VersionNumber;
		Versioning["overridden"] = Setting->bOverride_VersioningSettings != 0;
		Out["versioning"] = Versioning;

		sol::table CustomRange = Lua.create_table();
#if NSAI_MRG_HAS_PLAYBACK_RANGE_BOUND
		{
			sol::table Start = Lua.create_table();
			Start["type"] = ToStd(NeoLuaEnum::ToString(Setting->CustomPlaybackRangeStart.Type));
			Start["value"] = Setting->CustomPlaybackRangeStart.Value;
			Start["overridden"] = Setting->bOverride_CustomPlaybackRangeStart != 0;
			sol::table End = Lua.create_table();
			End["type"] = ToStd(NeoLuaEnum::ToString(Setting->CustomPlaybackRangeEnd.Type));
			End["value"] = Setting->CustomPlaybackRangeEnd.Value;
			End["overridden"] = Setting->bOverride_CustomPlaybackRangeEnd != 0;
			CustomRange["start"] = Start;
			CustomRange["finish"] = End;
			CustomRange["shape"] = std::string("bound");
		}
#else
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			CustomRange["start_frame"] = Setting->CustomPlaybackRangeStartFrame;
			CustomRange["end_frame"] = Setting->CustomPlaybackRangeEndFrame;
			CustomRange["start_overridden"] = Setting->bOverride_CustomPlaybackRangeStartFrame != 0;
			CustomRange["end_overridden"] = Setting->bOverride_CustomPlaybackRangeEndFrame != 0;
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
			CustomRange["shape"] = std::string("frames");
		}
#endif
		Out["custom_range"] = CustomRange;

		Out["timecode_start"] = ToStd(Setting->CustomTimecodeStart.ToString());
		Out["drop_frame_timecode"] = Setting->bDropFrameTimecode;

#if NSAI_MRG_HAS_RESOLUTION_QUERIES
		Out["desired"] = PointTable(Lua, UMovieGraphBlueprintLibrary::GetDesiredOutputResolution(Evaluated, AspectRatio));
		Out["overscanned"] = PointTable(Lua, UMovieGraphBlueprintLibrary::GetOverscannedResolution(Evaluated, Overscan, AspectRatio));
		Out["backbuffer"] = PointTable(Lua, UMovieGraphBlueprintLibrary::GetBackbufferResolution(Evaluated, Overscan, AspectRatio));
		const FIntRect Crop = UMovieGraphBlueprintLibrary::GetOverscanCropRectangle(Evaluated, Overscan, AspectRatio);
		sol::table CropRect = Lua.create_table();
		CropRect["min_x"] = Crop.Min.X;
		CropRect["min_y"] = Crop.Min.Y;
		CropRect["max_x"] = Crop.Max.X;
		CropRect["max_y"] = Crop.Max.Y;
		CropRect["width"] = Crop.Width();
		CropRect["height"] = Crop.Height();
		Out["crop_rect"] = CropRect;
		Out["resolution_queries"] = true;
#else
		// 5.5 only ships the deprecated GetEffectiveOutputResolution (C4996); report the named resolution only.
		Out["desired"] = PointTable(Lua, Setting->OutputResolution.Resolution);
		Out["resolution_queries"] = false;
		Out["resolution_note"] = std::string("unsupported: overscan/backbuffer/crop queries need UE 5.6+");
#endif
		return Out;
	}

	sol::table BuildEvaluationTable(sol::state_view& Lua, UMovieGraphConfig* Graph, FMRGEvaluation& Eval, float Overscan, float AspectRatio)
	{
		sol::table Result = Lua.create_table();
		UMovieGraphEvaluatedConfig* Evaluated = Eval.Evaluated.Get();
		Result["ok"] = true;

		sol::table Branches = Lua.create_table();
		int32 BranchIndex = 1;
		TArray<FName> BranchNames = Evaluated->GetBranchNames();
		for (const FName& Branch : BranchNames)
		{
			Branches[BranchIndex++] = ToStd(Branch.ToString());
		}
		Result["branches"] = Branches;
		Result["branch_count"] = BranchNames.Num();

		Result["output"] = BuildOutputSettingsTable(Lua, Evaluated, Graph, Overscan, AspectRatio);

		// File output nodes per branch (FileNameFormat read through reflection so 5.5-5.8 share one path).
		sol::table FileOutputs = Lua.create_table();
		int32 FileIndex = 1;
		for (const FName& Branch : BranchNames)
		{
			TArray<UMovieGraphFileOutputNode*> Nodes = Evaluated->GetSettingsForBranch<UMovieGraphFileOutputNode>(Branch, /*bIncludeCDOs=*/false);
			for (UMovieGraphFileOutputNode* Node : Nodes)
			{
				if (!Node) continue;
				sol::table Entry = Lua.create_table();
				Entry["branch"] = ToStd(Branch.ToString());
				Entry["class"] = ToStd(Node->GetClass()->GetName());
				if (FStrProperty* FormatProp = CastField<FStrProperty>(Node->GetClass()->FindPropertyByName(TEXT("FileNameFormat"))))
				{
					Entry["file_name_format"] = ToStd(FormatProp->GetPropertyValue_InContainer(Node));
				}
				FileOutputs[FileIndex++] = Entry;
			}
		}
		Result["file_outputs"] = FileOutputs;

		// Variables: evaluated values on 5.7+ (via the reflected, non-exported
		// GetVariableStringValueByName), graph defaults before that.
		const bool bHasEvaluatedVariables = HasEvaluatedVariableQuery(Evaluated);
		sol::table Variables = Lua.create_table();
		if (Graph)
		{
			for (UMovieGraphVariable* Variable : Graph->GetVariables(/*bIncludeGlobal=*/false))
			{
				if (!Variable) continue;
				const FString Name = Variable->GetMemberName();
				FString Value = Variable->GetValueSerializedString();
				if (bHasEvaluatedVariables)
				{
					FString EvaluatedValue;
					if (GetEvaluatedVariableString(Evaluated, Name, Value, EvaluatedValue))
					{
						Value = EvaluatedValue;
					}
				}
				Variables[ToStd(Name)] = ToStd(Value);
			}
		}
		Result["variables"] = Variables;
		Result["variables_source"] = std::string(bHasEvaluatedVariables ? "evaluated" : "graph_defaults");

		sol::table EvaluatedGraphs = Lua.create_table();
		int32 GraphIndex = 1;
		for (UMovieGraphConfig* EvaluatedGraph : GetEvaluatedGraphList(Evaluated))
		{
			if (EvaluatedGraph)
			{
				EvaluatedGraphs[GraphIndex++] = ToStd(EvaluatedGraph->GetPathName());
			}
		}
		Result["evaluated_graphs"] = EvaluatedGraphs;
		Result["job"] = Eval.Job ? ToStd(Eval.Job->GetPathName()) : std::string("");
		Result["job_is_transient"] = Eval.TransientQueue.IsValid();
		return Result;
	}

	struct FMRGEvaluateOpts
	{
		UMoviePipelineExecutorJob* Job = nullptr;
		int32 ShotIndex = 0;
		float Overscan = 0.0f;
		float AspectRatio = 0.0f;
	};

	bool ParseEvaluateOpts(sol::optional<sol::table> OptsIn, FMRGEvaluateOpts& Out, FString& OutError)
	{
		if (!OptsIn.has_value())
		{
			return true;
		}
		sol::table Opts = *OptsIn;
		if (sol::optional<int32> JobIndex = Opts.get<sol::optional<int32>>("job"))
		{
			Out.Job = ResolveQueueJobByIndex(*JobIndex, OutError);
			if (!Out.Job) return false;
		}
		if (sol::optional<int32> Shot = Opts.get<sol::optional<int32>>("shot_index")) Out.ShotIndex = *Shot;
		if (sol::optional<double> Overscan = Opts.get<sol::optional<double>>("overscan"))
		{
			if (*Overscan < 0.0 || *Overscan > 1.0) { OutError = TEXT("overscan must be between 0 and 1"); return false; }
			Out.Overscan = static_cast<float>(*Overscan);
		}
		if (sol::optional<double> Aspect = Opts.get<sol::optional<double>>("aspect_ratio"))
		{
			if (*Aspect < 0.0) { OutError = TEXT("aspect_ratio must be >= 0"); return false; }
			Out.AspectRatio = static_cast<float>(*Aspect);
		}
		return true;
	}

	/** Stage a Lua value (string export text, number, bool, table) into a property and report before committing. */
	bool StageNodePropertyValue(FProperty* Prop, UObject* Node, const sol::object& Value, NeoLuaProperty::FStagedPropertyValue& Staged, FString& OutError)
	{
		if (Value.is<std::string>())
		{
			return Staged.ImportText(NeoLuaStr::ToFString(Value.as<std::string>()), Node, OutError);
		}
		if (Value.get_type() == sol::type::lua_nil)
		{
			OutError = TEXT("value is nil");
			return false;
		}
		return Staged.Apply(Value, OutError);
	}

	bool SerializeVariableValue(UMovieGraphVariable* Variable, const sol::object& Value, FString& OutSerialized, FString& OutError)
	{
		const EMovieGraphValueType Type = Variable->GetValueType();
		const FString TypeName = NeoLuaEnum::ToString(Type);
		const bool bIsNumberType =
			Type == EMovieGraphValueType::Byte || Type == EMovieGraphValueType::Int32 || Type == EMovieGraphValueType::Int64 ||
			Type == EMovieGraphValueType::Float || Type == EMovieGraphValueType::Double ||
#if NSAI_MRG_HAS_SMALL_INT_TYPES
			Type == EMovieGraphValueType::Int8 || Type == EMovieGraphValueType::Int16 || Type == EMovieGraphValueType::UInt16 ||
#endif
			Type == EMovieGraphValueType::UInt32 || Type == EMovieGraphValueType::UInt64;
		const bool bIsIntegerType = bIsNumberType && Type != EMovieGraphValueType::Float && Type != EMovieGraphValueType::Double;

		if (Value.is<bool>())
		{
			if (Type != EMovieGraphValueType::Bool)
			{
				OutError = FString::Printf(TEXT("variable type is %s, got a boolean"), *TypeName);
				return false;
			}
			OutSerialized = Value.as<bool>() ? TEXT("True") : TEXT("False");
			return true;
		}
		if (Value.is<double>())
		{
			const double Number = Value.as<double>();
			if (!bIsNumberType)
			{
				OutError = FString::Printf(TEXT("variable type is %s, got a number"), *TypeName);
				return false;
			}
			if (bIsIntegerType)
			{
				if (!FMath::IsNearlyEqual(Number, FMath::RoundToDouble(Number)))
				{
					OutError = FString::Printf(TEXT("variable type is %s, got a non-integer number"), *TypeName);
					return false;
				}
				OutSerialized = FString::Printf(TEXT("%lld"), static_cast<int64>(Number));
			}
			else
			{
				OutSerialized = FString::SanitizeFloat(Number);
			}
			return true;
		}
		if (Value.is<std::string>())
		{
			const FString Text = NeoLuaStr::ToFString(Value.as<std::string>());
			if (Type == EMovieGraphValueType::Bool)
			{
				if (Text.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("false"), ESearchCase::IgnoreCase))
				{
					OutSerialized = Text.Equals(TEXT("true"), ESearchCase::IgnoreCase) ? TEXT("True") : TEXT("False");
					return true;
				}
				OutError = TEXT("variable type is Bool, string must be \"true\" or \"false\"");
				return false;
			}
			if (bIsNumberType && !Text.IsNumeric())
			{
				OutError = FString::Printf(TEXT("variable type is %s, string '%s' is not numeric"), *TypeName, *Text);
				return false;
			}
			OutSerialized = Text;
			return true;
		}
		OutError = FString::Printf(TEXT("unsupported Lua value type for a %s variable (use string, number or boolean)"), *TypeName);
		return false;
	}

	sol::table VariableInfoTable(sol::state_view& Lua, UMovieGraphVariable* Variable)
	{
		sol::table Info = Lua.create_table();
		Info["name"] = ToStd(Variable->GetMemberName());
		Info["category"] = ToStd(Variable->GetCategory());
		Info["description"] = ToStd(Variable->Description);
		Info["is_global"] = Variable->IsGlobal();
		Info["is_editable"] = Variable->IsEditable();
		Info["type"] = ToStd(NeoLuaEnum::ToString(Variable->GetValueType()));
		Info["container_type"] = ToStd(NeoLuaEnum::ToString(Variable->GetValueContainerType()));
		if (const UObject* TypeObject = Variable->GetValueTypeObject())
		{
			Info["type_object"] = ToStd(TypeObject->GetPathName());
		}
		Info["value"] = ToStd(Variable->GetValueSerializedString());
		Info["guid"] = ToStd(Variable->GetGuid().ToString(EGuidFormats::DigitsWithHyphens));
		return Info;
	}

	bool ParseFormatOpts(sol::optional<sol::table> OptsIn, FMovieGraphFilenameResolveParams& Params, FMRGEvaluation& Eval, bool& bAsPath, bool& bNextVersion, FString& OutError)
	{
		bAsPath = true;
		bNextVersion = true;
		Params.InitializationTime = FDateTime::UtcNow();
		if (!OptsIn.has_value())
		{
			return true;
		}
		sol::table Opts = *OptsIn;
		UMoviePipelineExecutorJob* Job = nullptr;
		if (sol::optional<int32> JobIndex = Opts.get<sol::optional<int32>>("job"))
		{
			Job = ResolveQueueJobByIndex(*JobIndex, OutError);
			if (!Job) return false;
		}
		UMovieGraphConfig* Graph = nullptr;
		if (sol::optional<std::string> GraphPath = Opts.get<sol::optional<std::string>>("graph"))
		{
			FString Path = NeoLuaStr::ToFString(*GraphPath);
			if (!Path.StartsWith(TEXT("/"))) Path = TEXT("/Game/") + Path;
			Graph = NeoLuaAsset::Resolve<UMovieGraphConfig>(Path);
			if (!Graph) { OutError = FString::Printf(TEXT("graph asset not found: %s"), *Path); return false; }
		}
		else if (Job && Job->IsUsingGraphConfiguration())
		{
			Graph = Job->GetGraphPreset();
		}
		const int32 ShotIndex = Opts.get_or("shot_index", 0);
		if (Graph)
		{
			if (!EvaluateGraph(Graph, Job, ShotIndex, Eval))
			{
				OutError = Eval.Error;
				return false;
			}
			Params.EvaluatedConfig = Eval.Evaluated.Get();
			Params.Job = Eval.Job;
			// ResolveFilenameFormatArguments looks settings up on RenderDataIdentifier.RootBranchName
			// (MovieGraphBlueprintLibrary.cpp:283); an unset branch trips the BranchConfig ensure
			// (MovieGraphConfig.h:485). Globals is the branch every graph has.
			if (Params.RenderDataIdentifier.RootBranchName.IsNone())
			{
				Params.RenderDataIdentifier.RootBranchName = UMovieGraphNode::GlobalsPinName;
			}
		}
		else
		{
			Params.Job = Job;
		}
		Params.RootFrameNumber = Opts.get_or("root_frame", 0);
		Params.ShotFrameNumber = Opts.get_or("shot_frame", 0);
		Params.RootFrameNumberRel = Opts.get_or("root_frame_rel", Params.RootFrameNumber);
		Params.ShotFrameNumberRel = Opts.get_or("shot_frame_rel", Params.ShotFrameNumber);
		Params.Version = Opts.get_or("version", 0);
		Params.ZeroPadFrameNumberCount = Opts.get_or("zero_pad", 4);
		Params.FrameNumberOffset = Opts.get_or("frame_offset", 0);
		Params.bEnsureAbsolutePath = Opts.get_or("ensure_absolute", true);
		if (sol::optional<std::string> Override = Opts.get<sol::optional<std::string>>("file_name_override"))
		{
			Params.FileNameOverride = NeoLuaStr::ToFString(*Override);
		}
		if (sol::optional<sol::table> Overrides = Opts.get<sol::optional<sol::table>>("format_overrides"))
		{
			for (const auto& Pair : *Overrides)
			{
				if (Pair.first.is<std::string>() && Pair.second.is<std::string>())
				{
					Params.FileNameFormatOverrides.Add(NeoLuaStr::ToFString(Pair.first.as<std::string>()), NeoLuaStr::ToFString(Pair.second.as<std::string>()));
				}
			}
		}
		bAsPath = Opts.get_or("as_path", true);
		bNextVersion = Opts.get_or("next", true);
		return true;
	}

	UMovieGraphPipeline* FindActiveGraphPipeline(FString& OutNote, bool& bOutLegacy)
	{
		using namespace NSAIMovieRenderQueueShared;
		bOutLegacy = false;
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem)
		{
			OutNote = TEXT("Movie Pipeline subsystem not available");
			return nullptr;
		}
		UMoviePipelineExecutorBase* Executor = Subsystem->GetActiveExecutor();
		if (!Executor)
		{
			OutNote = TEXT("no active executor");
			return nullptr;
		}
		UMoviePipelineBase* PipelineBase = GetActiveMoviePipeline(Executor);
		if (!PipelineBase)
		{
			OutNote = Executor->IsRendering() ? TEXT("executor is rendering but has no active pipeline yet (PIE starting)") : TEXT("executor idle");
			return nullptr;
		}
		UMovieGraphPipeline* GraphPipeline = Cast<UMovieGraphPipeline>(PipelineBase);
		if (!GraphPipeline)
		{
			bOutLegacy = true;
			OutNote = TEXT("active pipeline is a legacy UMoviePipeline — use mrq_render_progress");
			return nullptr;
		}
		return GraphPipeline;
	}
}

// ─── Public helpers used by LuaBinding_MovieRenderQueue.cpp ───

sol::table NSAIMovieRenderGraph::BuildGraphPipelineStatus(sol::state_view& Lua, UMovieGraphPipeline* Pipeline)
{
	sol::table Status = Lua.create_table();
	if (!Pipeline)
	{
		Status["active"] = false;
		return Status;
	}
	Status["active"] = true;
	Status["pipeline_type"] = std::string("graph");
	Status["state"] = ToStd(NeoLuaEnum::ToString(UMovieGraphBlueprintLibrary::GetPipelineState(Pipeline)));
	Status["completion"] = static_cast<double>(UMovieGraphBlueprintLibrary::GetCompletionPercentage(Pipeline));
	Status["job_name"] = ToStd(UMovieGraphBlueprintLibrary::GetJobName(Pipeline).ToString());
	Status["author"] = ToStd(UMovieGraphBlueprintLibrary::GetJobAuthor(Pipeline).ToString());
	Status["initialization_time"] = ToStd(UMovieGraphBlueprintLibrary::GetJobInitializationTime(Pipeline).ToIso8601());
	Status["shutdown_requested"] = Pipeline->IsShutdownRequested();
	Status["version"] = UMovieGraphBlueprintLibrary::GetCurrentVersionNumber(Pipeline);

	int32 CurrentFrame = 0, TotalFrames = 0;
	UMovieGraphBlueprintLibrary::GetOverallOutputFrames(Pipeline, CurrentFrame, TotalFrames);
	sol::table Frames = Lua.create_table();
	Frames["current"] = CurrentFrame;
	Frames["total"] = TotalFrames;
	Status["frames"] = Frames;

	int32 CurrentSegment = 0, TotalSegments = 0;
	UMovieGraphBlueprintLibrary::GetOverallSegmentCounts(Pipeline, CurrentSegment, TotalSegments);
	FText Outer, Inner;
	UMovieGraphBlueprintLibrary::GetCurrentSegmentName(Pipeline, Outer, Inner);
	sol::table Segments = Lua.create_table();
	Segments["current"] = CurrentSegment;
	Segments["total"] = TotalSegments;
	Segments["state"] = ToStd(NeoLuaEnum::ToString(UMovieGraphBlueprintLibrary::GetCurrentSegmentState(Pipeline)));
	Segments["outer"] = ToStd(Outer.ToString());
	Segments["inner"] = ToStd(Inner.ToString());
	Status["segments"] = Segments;

	const FMoviePipelineSegmentWorkMetrics Metrics = UMovieGraphBlueprintLibrary::GetCurrentSegmentWorkMetrics(Pipeline);
	sol::table Work = Lua.create_table();
	Work["segment_name"] = ToStd(Metrics.SegmentName);
	Work["output_frame_index"] = Metrics.OutputFrameIndex;
	Work["total_output_frames"] = Metrics.TotalOutputFrameCount;
	Work["sub_sample_index"] = Metrics.OutputSubSampleIndex;
	Work["total_sub_samples"] = Metrics.TotalSubSampleCount;
	Work["warm_up_frame_index"] = Metrics.EngineWarmUpFrameIndex;
	Work["total_warm_up_frames"] = Metrics.TotalEngineWarmUpFrameCount;
	Status["work_metrics"] = Work;

	FTimespan Estimate;
	if (UMovieGraphBlueprintLibrary::GetEstimatedTimeRemaining(Pipeline, Estimate))
	{
		Status["estimated_remaining_seconds"] = Estimate.GetTotalSeconds();
	}

	Status["root_timecode"] = ToStd(UMovieGraphBlueprintLibrary::GetRootTimecode(Pipeline).ToString());
	Status["root_frame"] = UMovieGraphBlueprintLibrary::GetRootFrameNumber(Pipeline).Value;
	Status["shot_timecode"] = ToStd(UMovieGraphBlueprintLibrary::GetCurrentShotTimecode(Pipeline).ToString());
	Status["shot_frame"] = UMovieGraphBlueprintLibrary::GetCurrentShotFrameNumber(Pipeline).Value;

	sol::table Camera = Lua.create_table();
	Camera["focus_distance"] = static_cast<double>(UMovieGraphBlueprintLibrary::GetCurrentFocusDistance(Pipeline));
	Camera["focal_length"] = static_cast<double>(UMovieGraphBlueprintLibrary::GetCurrentFocalLength(Pipeline));
	Camera["aperture"] = static_cast<double>(UMovieGraphBlueprintLibrary::GetCurrentAperture(Pipeline));
	if (UCineCameraComponent* Cine = UMovieGraphBlueprintLibrary::GetCurrentCineCamera(Pipeline))
	{
		Camera["component"] = ToStd(Cine->GetPathName());
	}
	Status["camera"] = Camera;

	if (UMoviePipelineExecutorShot* Shot = UMovieGraphBlueprintLibrary::GetCurrentExecutorShot(Pipeline))
	{
		sol::table ShotInfo = Lua.create_table();
		ShotInfo["outer_name"] = ToStd(Shot->OuterName);
		ShotInfo["inner_name"] = ToStd(Shot->InnerName);
		ShotInfo["enabled"] = Shot->bEnabled;
		Status["shot"] = ShotInfo;
	}
	if (UMoviePipelineExecutorJob* Job = Pipeline->GetCurrentJob())
	{
		Status["job"] = ToStd(Job->GetPathName());
		Status["sequence"] = ToStd(Job->Sequence.GetAssetPathString());
	}
	Status["shot_index"] = Pipeline->GetCurrentShotIndex() + 1;
	Status["active_shots"] = Pipeline->GetActiveShotList().Num();
	return Status;
}

void NSAIMovieRenderGraph::ExtendGraphHandle(sol::state_view& Lua, sol::table& GraphHandle, TWeakObjectPtr<UMovieGraphConfig> WeakGraph, FLuaSessionData& Session)
{
	using namespace NSAIMovieRenderQueueShared;
	// graph:evaluate(opts?)
	GraphHandle.set_function("evaluate", [WeakGraph, &Session](sol::table, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:evaluate"), TEXT("graph no longer valid"));
		FMRGEvaluateOpts Opts;
		FString Error;
		if (!ParseEvaluateOpts(OptsIn, Opts, Error)) return MRGFail(L, Session, TEXT("graph:evaluate"), Error);
		FMRGEvaluation Eval;
		if (!EvaluateGraph(Graph, Opts.Job, Opts.ShotIndex, Eval)) return MRGFail(L, Session, TEXT("graph:evaluate"), Eval.Error);
		sol::table Result = BuildEvaluationTable(L, Graph, Eval, Opts.Overscan, Opts.AspectRatio);
		Session.Log(FString::Printf(TEXT("[OK] graph:evaluate -> %d branches"), Eval.Evaluated->GetBranchNames().Num()));
		return sol::make_object(L, Result);
	});

	// graph:output_settings(opts?)
	GraphHandle.set_function("output_settings", [WeakGraph, &Session](sol::table, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:output_settings"), TEXT("graph no longer valid"));
		FMRGEvaluateOpts Opts;
		FString Error;
		if (!ParseEvaluateOpts(OptsIn, Opts, Error)) return MRGFail(L, Session, TEXT("graph:output_settings"), Error);
		FMRGEvaluation Eval;
		if (!EvaluateGraph(Graph, Opts.Job, Opts.ShotIndex, Eval)) return MRGFail(L, Session, TEXT("graph:output_settings"), Eval.Error);
		return sol::make_object(L, BuildOutputSettingsTable(L, Eval.Evaluated.Get(), Graph, Opts.Overscan, Opts.AspectRatio));
	});

	// graph:resolution(opts?)
	GraphHandle.set_function("resolution", [WeakGraph, &Session](sol::table, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
#if NSAI_MRG_HAS_RESOLUTION_QUERIES
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:resolution"), TEXT("graph no longer valid"));
		FMRGEvaluateOpts Opts;
		FString Error;
		if (!ParseEvaluateOpts(OptsIn, Opts, Error)) return MRGFail(L, Session, TEXT("graph:resolution"), Error);
		FMRGEvaluation Eval;
		if (!EvaluateGraph(Graph, Opts.Job, Opts.ShotIndex, Eval)) return MRGFail(L, Session, TEXT("graph:resolution"), Eval.Error);
		sol::table Output = BuildOutputSettingsTable(L, Eval.Evaluated.Get(), Graph, Opts.Overscan, Opts.AspectRatio);
		sol::table Result = L.create_table();
		Result["ok"] = true;
		Result["desired"] = Output.get<sol::object>("desired");
		Result["overscanned"] = Output.get<sol::object>("overscanned");
		Result["backbuffer"] = Output.get<sol::object>("backbuffer");
		Result["crop_rect"] = Output.get<sol::object>("crop_rect");
		Result["resolution"] = Output.get<sol::object>("resolution");
		Result["overscan"] = static_cast<double>(Opts.Overscan);
		Result["aspect_ratio"] = static_cast<double>(Opts.AspectRatio);
		return sol::make_object(L, Result);
#else
		return MRGUnsupported(L, Session, TEXT("graph:resolution"), TEXT("5.6"), TEXT("GetDesiredOutputResolution/GetOverscannedResolution/GetBackbufferResolution"));
#endif
	});

	// graph:output_directory()
	GraphHandle.set_function("output_directory", [WeakGraph, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:output_directory"), TEXT("graph no longer valid"));
		FString Directory;
		Graph->GetOutputDirectory(Directory);
		return sol::make_object(L, ToStd(Directory));
	});

	// graph:branches()
	GraphHandle.set_function("branches", [WeakGraph, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:branches"), TEXT("graph no longer valid"));
		sol::table Result = L.create_table();
		int32 Index = 1;
		for (const FName& Branch : GraphBranchNames(Graph))
		{
			Result[Index++] = ToStd(Branch.ToString());
		}
		return sol::make_object(L, Result);
	});

	// graph:nodes_for_branch(branch, class?, exact?)
	GraphHandle.set_function("nodes_for_branch", [WeakGraph, &Session](sol::table, const std::string& Branch, sol::optional<std::string> ClassOpt, sol::optional<bool> ExactOpt, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
#if NSAI_MRG_HAS_NODE_SEARCH
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:nodes_for_branch"), TEXT("graph no longer valid"));
		UClass* Filter = UMovieGraphSettingNode::StaticClass();
		if (ClassOpt.has_value() && !ClassOpt->empty())
		{
			Filter = ResolveMovieGraphNodeClass(NeoLuaStr::ToFString(*ClassOpt));
			if (!Filter) return MRGFail(L, Session, TEXT("graph:nodes_for_branch"), FString::Printf(TEXT("node class not found: %s"), *NeoLuaStr::ToFString(*ClassOpt)));
		}
		const FName BranchName(*NeoLuaStr::ToFString(Branch));
		if (!Graph->GetBranchNames().Contains(BranchName))
		{
			return MRGFail(L, Session, TEXT("graph:nodes_for_branch"), FString::Printf(TEXT("branch not found: %s"), *BranchName.ToString()));
		}
		sol::table Result = L.create_table();
		int32 Index = 1;
		for (UMovieGraphNode* Node : Graph->GetNodesForBranch(Filter, BranchName, ExactOpt.value_or(false)))
		{
			if (Node) Result[Index++] = BuildMovieGraphNodeInfo(L, Node);
		}
		return sol::make_object(L, Result);
#else
		return MRGUnsupported(L, Session, TEXT("graph:nodes_for_branch"), TEXT("5.6"), TEXT("UMovieGraphConfig::GetNodesForBranch"));
#endif
	});

	// graph:nodes_for_tag(tag, class?, branch?)
	GraphHandle.set_function("nodes_for_tag", [WeakGraph, &Session](sol::table, const std::string& Tag, sol::optional<std::string> ClassOpt, sol::optional<std::string> BranchOpt, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
#if NSAI_MRG_HAS_NODE_SEARCH
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:nodes_for_tag"), TEXT("graph no longer valid"));
		UClass* Filter = nullptr;
		if (ClassOpt.has_value() && !ClassOpt->empty())
		{
			Filter = ResolveMovieGraphNodeClass(NeoLuaStr::ToFString(*ClassOpt));
			if (!Filter) return MRGFail(L, Session, TEXT("graph:nodes_for_tag"), FString::Printf(TEXT("node class not found: %s"), *NeoLuaStr::ToFString(*ClassOpt)));
		}
		const FName BranchName = (BranchOpt.has_value() && !BranchOpt->empty()) ? FName(*NeoLuaStr::ToFString(*BranchOpt)) : NAME_None;
		sol::table Result = L.create_table();
		int32 Index = 1;
		for (UMovieGraphNode* Node : Graph->GetNodesForTag(NeoLuaStr::ToFString(Tag), Filter, BranchName, /*bExactMatch=*/false))
		{
			if (Node) Result[Index++] = BuildMovieGraphNodeInfo(L, Node);
		}
		return sol::make_object(L, Result);
#else
		return MRGUnsupported(L, Session, TEXT("graph:nodes_for_tag"), TEXT("5.6"), TEXT("UMovieGraphConfig::GetNodesForTag"));
#endif
	});

	// graph:get_node_property(node_id, name)
	GraphHandle.set_function("get_node_property", [WeakGraph, &Session](sol::table, const std::string& NodeId, const std::string& PropName, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:get_node_property -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphNode* Node = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(NodeId));
		if (!Node) { Session.Log(TEXT("[FAIL] graph:get_node_property -> node not found")); return sol::lua_nil; }
		FProperty* Prop = NeoLuaProperty::FindPropertyByName(Node->GetClass(), NeoLuaStr::ToFString(PropName));
		if (!Prop) { Session.Log(FString::Printf(TEXT("[FAIL] graph:get_node_property -> property not found: %s"), *NeoLuaStr::ToFString(PropName))); return sol::lua_nil; }
		FString Value;
		Prop->ExportTextItem_InContainer(Value, Node, nullptr, nullptr, PPF_None);
		return sol::make_object(L, ToStd(Value));
	});

	// graph:set_node_property(node_id, name, value)
	GraphHandle.set_function("set_node_property", [WeakGraph, &Session](sol::table, const std::string& NodeId, const std::string& PropName, sol::object Value, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:set_node_property"), TEXT("graph no longer valid"));
		UMovieGraphNode* Node = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(NodeId));
		if (!Node) return MRGFail(L, Session, TEXT("graph:set_node_property"), FString::Printf(TEXT("node not found: %s"), *NeoLuaStr::ToFString(NodeId)));
		const FString FPropName = NeoLuaStr::ToFString(PropName);
		FProperty* Prop = NeoLuaProperty::FindPropertyByName(Node->GetClass(), FPropName);
		if (!Prop) return MRGFail(L, Session, TEXT("graph:set_node_property"), FString::Printf(TEXT("property not found on %s: %s"), *Node->GetClass()->GetName(), *FPropName));
		if (Prop->HasAnyPropertyFlags(CPF_Deprecated))
		{
			return MRGFail(L, Session, TEXT("graph:set_node_property"), FString::Printf(TEXT("property is deprecated: %s"), *FPropName));
		}

		// Validate before mutate: stage into scratch memory, refuse on any import/convert error.
		void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Node);
		NeoLuaProperty::FStagedPropertyValue Staged(Prop, ValuePtr);
		FString Error;
		if (!StageNodePropertyValue(Prop, Node, Value, Staged, Error))
		{
			return MRGFail(L, Session, TEXT("graph:set_node_property"), FString::Printf(TEXT("cannot set %s: %s"), *FPropName, *Error));
		}

		FBoolProperty* OverrideProp = UMovieGraphConfig::FindOverridePropertyForRealProperty(Node->GetClass(), Prop);
		const bool bAlreadyOverridden = OverrideProp && OverrideProp->GetPropertyValue_InContainer(Node);
		const bool bValueChanged = !Staged.IsIdentical(ValuePtr);
		if (!bValueChanged && (bAlreadyOverridden || !OverrideProp))
		{
			Session.Log(FString::Printf(TEXT("[OK] graph:set_node_property -> %s unchanged"), *FPropName));
			return sol::make_object(L, true);
		}

		FMRGOwnedTransaction Transaction(LOCTEXT("SetNodeProperty", "NeoStack: Set Movie Graph Node Property"));
		Graph->Modify();
		Node->Modify();
		Node->PreEditChange(Prop);
		if (bValueChanged)
		{
			Staged.Commit(ValuePtr);
		}
		if (OverrideProp && !bAlreadyOverridden)
		{
			OverrideProp->SetPropertyValue_InContainer(Node, true);
		}
		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ValueSet);
		Node->PostEditChangeProperty(Event);
		if (OverrideProp && !bAlreadyOverridden)
		{
			FPropertyChangedEvent OverrideEvent(OverrideProp, EPropertyChangeType::ValueSet);
			Node->PostEditChangeProperty(OverrideEvent);
		}
		Graph->MarkPackageDirty();

		FString NewValue;
		Prop->ExportTextItem_InContainer(NewValue, Node, nullptr, nullptr, PPF_None);
		Session.Log(FString::Printf(TEXT("[OK] graph:set_node_property -> %s = %s%s"), *FPropName, *NewValue, OverrideProp ? TEXT(" (override on)") : TEXT("")));
		return sol::make_object(L, true);
	});

	// graph:get_variable(name)
	GraphHandle.set_function("get_variable", [WeakGraph, &Session](sol::table, const std::string& Name, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) { Session.Log(TEXT("[FAIL] graph:get_variable -> graph no longer valid")); return sol::lua_nil; }
		UMovieGraphVariable* Variable = GraphVariableByName(Graph, NeoLuaStr::ToFString(Name));
		if (!Variable) { Session.Log(FString::Printf(TEXT("[FAIL] graph:get_variable -> variable not found: %s"), *NeoLuaStr::ToFString(Name))); return sol::lua_nil; }
		return sol::make_object(L, VariableInfoTable(L, Variable));
	});

	// graph:set_variable(name, value)
	GraphHandle.set_function("set_variable", [WeakGraph, &Session](sol::table, const std::string& Name, sol::object Value, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:set_variable"), TEXT("graph no longer valid"));
		const FString VarName = NeoLuaStr::ToFString(Name);
		UMovieGraphVariable* Variable = GraphVariableByName(Graph, VarName);
		if (!Variable) return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("variable not found: %s"), *VarName));
		if (Variable->IsGlobal()) return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("'%s' is a global variable; its value is provided by the graph at render time"), *VarName));
		if (!Variable->IsEditable()) return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("'%s' is not editable"), *VarName));
		if (Variable->GetValueContainerType() != EMovieGraphContainerType::None)
		{
			return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("'%s' is a container variable (%s); only scalar values are supported"), *VarName, *NeoLuaEnum::ToString(Variable->GetValueContainerType())));
		}

		FString Serialized, Error;
		if (!SerializeVariableValue(Variable, Value, Serialized, Error))
		{
			return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("cannot set '%s': %s"), *VarName, *Error));
		}

		const FString Previous = Variable->GetValueSerializedString();
		if (Previous == Serialized)
		{
			Session.Log(FString::Printf(TEXT("[OK] graph:set_variable -> %s unchanged"), *VarName));
			return sol::make_object(L, true);
		}

		FMRGOwnedTransaction Transaction(LOCTEXT("SetVariable", "NeoStack: Set Movie Graph Variable"));
		Graph->Modify();
		Variable->Modify();
		if (!Variable->SetValueSerializedString(Serialized))
		{
			// Engine rejected the serialized form; restore the previous value and refuse.
			Variable->SetValueSerializedString(Previous);
			Transaction.CancelIfOwned();
			return MRGFail(L, Session, TEXT("graph:set_variable"), FString::Printf(TEXT("engine rejected value '%s' for %s variable '%s'"), *Serialized, *NeoLuaEnum::ToString(Variable->GetValueType()), *VarName));
		}
		Variable->PostEditChange();
		Graph->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] graph:set_variable -> %s = %s"), *VarName, *Variable->GetValueSerializedString()));
		return sol::make_object(L, true);
	});

	// graph:remove_node(node_id)
	GraphHandle.set_function("remove_node", [WeakGraph, &Session](sol::table, const std::string& NodeId, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMovieGraphConfig* Graph = WeakGraph.Get();
		if (!Graph) return MRGFail(L, Session, TEXT("graph:remove_node"), TEXT("graph no longer valid"));
		const FString Id = NeoLuaStr::ToFString(NodeId);
		if (Id.Equals(TEXT("input"), ESearchCase::IgnoreCase) || Id.Equals(TEXT("output"), ESearchCase::IgnoreCase))
		{
			return MRGFail(L, Session, TEXT("graph:remove_node"), TEXT("the Input and Output nodes cannot be removed"));
		}
		UMovieGraphNode* Node = FindMovieGraphNodeById(Graph, Id);
		if (!Node) return MRGFail(L, Session, TEXT("graph:remove_node"), FString::Printf(TEXT("node not found: %s"), *Id));
		FMRGOwnedTransaction Transaction(LOCTEXT("RemoveNode", "NeoStack: Remove Movie Graph Node"));
		Graph->Modify();
		Node->Modify();
		const bool bRemoved = Graph->RemoveNode(Node);
		if (!bRemoved)
		{
			Transaction.CancelIfOwned();
			return MRGFail(L, Session, TEXT("graph:remove_node"), TEXT("UMovieGraphConfig::RemoveNode returned false"));
		}
		Graph->MarkPackageDirty();
		Session.Log(FString::Printf(TEXT("[OK] graph:remove_node -> %s"), *Id));
		return sol::make_object(L, true);
	});

	// graph:insert_before(node_id, class, pin?) / graph:insert_after(node_id, class, pin?)
	auto BindInsert = [&GraphHandle, WeakGraph, &Session](const char* Verb, bool bBefore)
	{
		GraphHandle.set_function(Verb, [WeakGraph, &Session, Verb, bBefore](sol::table, const std::string& NodeId, const std::string& ClassName, sol::optional<std::string> PinOpt, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			const FString VerbName = FString::Printf(TEXT("graph:%s"), UTF8_TO_TCHAR(Verb));
#if NSAI_MRG_HAS_INSERT_NODES
			UMovieGraphConfig* Graph = WeakGraph.Get();
			if (!Graph) return MRGFail(L, Session, *VerbName, TEXT("graph no longer valid"));
			UMovieGraphNode* Target = FindMovieGraphNodeById(Graph, NeoLuaStr::ToFString(NodeId));
			if (!Target) return MRGFail(L, Session, *VerbName, FString::Printf(TEXT("node not found: %s"), *NeoLuaStr::ToFString(NodeId)));
			UClass* NodeClass = ResolveMovieGraphNodeClass(NeoLuaStr::ToFString(ClassName));
			if (!NodeClass) return MRGFail(L, Session, *VerbName, FString::Printf(TEXT("node class not found: %s"), *NeoLuaStr::ToFString(ClassName)));
			// InsertBefore looks the pin up on the target's input side, InsertAfter on its output side
			// (MovieGraphConfig.cpp:899 / :950). Setting nodes have one unlabelled branch pin per side, so a
			// named request ("Globals") maps onto it through ResolveMovieGraphPinLabel; an omitted pin is NAME_None.
			bool bMapped = false;
			const FName PinLabel = ResolveMovieGraphPinLabel(Target, PinOpt.has_value() ? NeoLuaStr::ToFString(*PinOpt) : FString(), /*bOutputPin=*/!bBefore, bMapped);
			if (bMapped)
			{
				Session.Log(FString::Printf(TEXT("[INFO] %s -> pin '%s' mapped onto the node's single unlabelled branch pin"), *VerbName, UTF8_TO_TCHAR(PinOpt->c_str())));
			}
			FMRGOwnedTransaction Transaction(LOCTEXT("InsertNode", "NeoStack: Insert Movie Graph Node"));
			Graph->Modify();
			Target->Modify();
			UMovieGraphNode* NewNode = bBefore ? Graph->InsertBefore(Target, NodeClass, PinLabel) : Graph->InsertAfter(Target, NodeClass, PinLabel);
			if (!NewNode)
			{
				Transaction.CancelIfOwned();
				return MRGFail(L, Session, *VerbName, FString::Printf(TEXT("%s returned nullptr (pin '%s' not found or not connectable)"), bBefore ? TEXT("InsertBefore") : TEXT("InsertAfter"), *PinLabel.ToString()));
			}
			Graph->MarkPackageDirty();
			Session.Log(FString::Printf(TEXT("[OK] %s -> %s"), *VerbName, *NewNode->GetClass()->GetName()));
			return sol::make_object(L, BuildMovieGraphNodeInfo(L, NewNode));
#else
			return MRGUnsupported(L, Session, *VerbName, TEXT("5.8"), bBefore ? TEXT("UMovieGraphConfig::InsertBefore") : TEXT("UMovieGraphConfig::InsertAfter"));
#endif
		});
	};
	BindInsert("insert_before", true);
	BindInsert("insert_after", false);
}

void NSAIMovieRenderGraph::ExtendJobHandle(sol::state_view& Lua, sol::table& JobHandle, TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob, FLuaSessionData& Session)
{
	// job:output_directory()
	JobHandle.set_function("output_directory", [WeakJob, &Session](sol::table, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMoviePipelineExecutorJob* Job = WeakJob.Get();
		if (!Job) return MRGFail(L, Session, TEXT("job:output_directory"), TEXT("job no longer valid"));
		sol::table Result = L.create_table();
#if NSAI_MRG_HAS_TRY_RESOLVE_OUTPUT
		FText Error;
		const FString Path = UMoviePipelineEditorBlueprintLibrary::TryResolveOutputDirectoryFromJob(Job, Error);
		Result["path"] = ToStd(Path);
		Result["ok"] = !Path.IsEmpty();
		if (!Error.IsEmpty()) Result["error"] = ToStd(Error.ToString());
#else
		const FString Path = UMoviePipelineEditorBlueprintLibrary::ResolveOutputDirectoryFromJob(Job);
		Result["path"] = ToStd(Path);
		Result["ok"] = !Path.IsEmpty();
		if (Path.IsEmpty()) Result["error"] = std::string("ResolveOutputDirectoryFromJob returned an empty path (reason strings need UE 5.8)");
#endif
		return sol::make_object(L, Result);
	});

	// job:evaluate(shot_index?)
	JobHandle.set_function("evaluate", [WeakJob, &Session](sol::table, sol::optional<int32> ShotIndexOpt, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMoviePipelineExecutorJob* Job = WeakJob.Get();
		if (!Job) return MRGFail(L, Session, TEXT("job:evaluate"), TEXT("job no longer valid"));
		if (!Job->IsUsingGraphConfiguration()) return MRGFail(L, Session, TEXT("job:evaluate"), TEXT("job is not using a graph configuration (call job:set_graph first)"));
		UMovieGraphConfig* Graph = Job->GetGraphPreset();
		if (!Graph) return MRGFail(L, Session, TEXT("job:evaluate"), TEXT("job has no graph preset"));
		FMRGEvaluation Eval;
		if (!EvaluateGraph(Graph, Job, ShotIndexOpt.value_or(0), Eval)) return MRGFail(L, Session, TEXT("job:evaluate"), Eval.Error);
		sol::table Result = BuildEvaluationTable(L, Graph, Eval, 0.0f, 0.0f);
		Session.Log(TEXT("[OK] job:evaluate"));
		return sol::make_object(L, Result);
	});
}

// ─── Globals ───

static void BindMovieRenderGraphGlobals(sol::state& Lua, FLuaSessionData& Session)
{
	using namespace NSAIMovieRenderQueueShared;
	// mrg_support()
	Lua.set_function("mrg_support", [](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table T = L.create_table();
		T["ok"] = true;
		T["available"] = true;
		T["plugin_enabled"] = true;
		T["engine_version"] = ToStd(FString::Printf(TEXT("%d.%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION, ENGINE_PATCH_VERSION));
		T["reason"] = std::string("");
		sol::table Features = L.create_table();
		Features["resolution_queries"] = static_cast<bool>(NSAI_MRG_HAS_RESOLUTION_QUERIES);
		Features["node_search"] = static_cast<bool>(NSAI_MRG_HAS_NODE_SEARCH);
		Features["playback_range_bound"] = static_cast<bool>(NSAI_MRG_HAS_PLAYBACK_RANGE_BOUND);
		Features["format_arguments"] = static_cast<bool>(NSAI_MRG_HAS_FORMAT_ARGUMENTS);
		Features["evaluated_variables"] = static_cast<bool>(NSAI_MRG_HAS_EVALUATED_VARIABLES);
		Features["insert_nodes"] = static_cast<bool>(NSAI_MRG_HAS_INSERT_NODES);
		Features["output_directory_reason"] = static_cast<bool>(NSAI_MRG_HAS_TRY_RESOLVE_OUTPUT);
		Features["adapt_resolution"] = static_cast<bool>(NSAI_MRG_HAS_ADAPT_RESOLUTION);
		Features["small_int_variables"] = static_cast<bool>(NSAI_MRG_HAS_SMALL_INT_TYPES);
		T["features"] = Features;
		return sol::make_object(L, T);
	});

	// mrg_named_resolutions()
	Lua.set_function("mrg_named_resolutions", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		const UMovieGraphProjectSettings* Settings = GetDefault<UMovieGraphProjectSettings>();
		if (!Settings) return MRGFail(L, Session, TEXT("mrg_named_resolutions"), TEXT("UMovieGraphProjectSettings not available"));
		sol::table Result = L.create_table();
		sol::table Items = L.create_table();
		int32 Index = 1;
		for (const FMovieGraphNamedResolution& Res : Settings->DefaultNamedResolutions)
		{
			Items[Index++] = NamedResolutionTable(L, Res, Res.IsValid());
		}
		Result["items"] = Items;
		Result["count"] = Settings->DefaultNamedResolutions.Num();
		Result["default_profile"] = ToStd(FMovieGraphNamedResolution::DefaultResolutionName.ToString());
		Result["custom_profile"] = ToStd(FMovieGraphNamedResolution::CustomEntryName.ToString());
		return sol::make_object(L, Result);
	});

	// mrg_named_resolution(profile_or_size)
	Lua.set_function("mrg_named_resolution", [&Session](sol::object Arg, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		if (Arg.is<std::string>())
		{
			const FName Profile(*NeoLuaStr::ToFString(Arg.as<std::string>()));
			// NamedResolutionFromProfile throws a Kismet exception on unknown names (MovieGraphBlueprintLibrary.h:267-272); check first.
			if (!UMovieGraphBlueprintLibrary::IsNamedResolutionValid(Profile))
			{
				sol::table T = L.create_table();
				T["profile"] = ToStd(Profile.ToString());
				T["valid"] = false;
				T["width"] = 0;
				T["height"] = 0;
				T["error"] = ToStd(FString::Printf(TEXT("unknown resolution profile '%s' (see mrg_named_resolutions)"), *Profile.ToString()));
				Session.Log(FString::Printf(TEXT("[WARN] mrg_named_resolution -> unknown profile '%s'"), *Profile.ToString()));
				return sol::make_object(L, T);
			}
			return sol::make_object(L, NamedResolutionTable(L, UMovieGraphBlueprintLibrary::NamedResolutionFromProfile(Profile), true));
		}
		if (Arg.is<sol::table>())
		{
			sol::table Size = Arg.as<sol::table>();
			sol::optional<int32> W = Size.get<sol::optional<int32>>("width");
			sol::optional<int32> H = Size.get<sol::optional<int32>>("height");
			if (!W.has_value()) W = Size.get<sol::optional<int32>>("x");
			if (!H.has_value()) H = Size.get<sol::optional<int32>>("y");
			if (!W.has_value() || !H.has_value()) return MRGFail(L, Session, TEXT("mrg_named_resolution"), TEXT("size table needs width and height"));
			if (*W <= 0 || *H <= 0) return MRGFail(L, Session, TEXT("mrg_named_resolution"), TEXT("width and height must be > 0"));
			const FMovieGraphNamedResolution Res = UMovieGraphBlueprintLibrary::NamedResolutionFromSize(*W, *H);
			return sol::make_object(L, NamedResolutionTable(L, Res, Res.IsValid()));
		}
		return MRGFail(L, Session, TEXT("mrg_named_resolution"), TEXT("argument must be a profile name string or {width=,height=}"));
	});

	// mrg_resolve_format(format_string, opts?)
	Lua.set_function("mrg_resolve_format", [&Session](const std::string& Format, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FMovieGraphFilenameResolveParams Params;
		FMRGEvaluation Eval;
		bool bAsPath = true, bNext = true;
		FString Error;
		if (!ParseFormatOpts(OptsIn, Params, Eval, bAsPath, bNext, Error)) return MRGFail(L, Session, TEXT("mrg_resolve_format"), Error);

		FMovieGraphResolveArgs Args;
		FString Resolved;
		FString Warning;
		if (bAsPath)
		{
			Resolved = UMovieGraphBlueprintLibrary::ResolveFilenameFormatArguments(NeoLuaStr::ToFString(Format), Params, Args);
		}
		else
		{
#if NSAI_MRG_HAS_FORMAT_ARGUMENTS
			Resolved = UMovieGraphBlueprintLibrary::ResolveFormatArguments(NeoLuaStr::ToFString(Format), Params, Args);
#else
			Resolved = UMovieGraphBlueprintLibrary::ResolveFilenameFormatArguments(NeoLuaStr::ToFString(Format), Params, Args);
			Warning = TEXT("as_path=false needs UE 5.7+ (ResolveFormatArguments); fell back to ResolveFilenameFormatArguments which sanitises the result as a file path");
#endif
		}

		sol::table Result = L.create_table();
		Result["ok"] = true;
		Result["resolved"] = ToStd(Resolved);
		sol::table Arguments = L.create_table();
		for (const TPair<FString, FString>& Pair : Args.FilenameArguments) Arguments[ToStd(Pair.Key)] = ToStd(Pair.Value);
		Result["arguments"] = Arguments;
		sol::table Metadata = L.create_table();
		for (const TPair<FString, FString>& Pair : Args.FileMetadata) Metadata[ToStd(Pair.Key)] = ToStd(Pair.Value);
		Result["metadata"] = Metadata;
		Result["evaluated"] = Eval.Evaluated.IsValid();
		if (!Warning.IsEmpty())
		{
			Result["warning"] = ToStd(Warning);
			Session.Log(FString::Printf(TEXT("[WARN] mrg_resolve_format -> %s"), *Warning));
		}
		Session.Log(FString::Printf(TEXT("[OK] mrg_resolve_format -> %s"), *Resolved));
		return sol::make_object(L, Result);
	});

	// mrg_resolve_version(opts)
	Lua.set_function("mrg_resolve_version", [&Session](sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FMovieGraphFilenameResolveParams Params;
		FMRGEvaluation Eval;
		bool bAsPath = true, bNext = true;
		FString Error;
		if (!ParseFormatOpts(OptsIn, Params, Eval, bAsPath, bNext, Error)) return MRGFail(L, Session, TEXT("mrg_resolve_version"), Error);
		if (!Params.EvaluatedConfig)
		{
			// ResolveVersionNumber raises a LogScript Error via FFrame::KismetExecutionMessage when the evaluated config is null
			// (MovieRenderPipelineCore/Private/Graph/MovieGraphBlueprintLibrary.cpp:447-450); refuse before calling the engine.
			Session.Log(TEXT("[FAIL] mrg_resolve_version -> opts.graph (or a graph-mode opts.job) is required so the Output Setting node can be evaluated"));
			sol::table Refused = L.create_table();
			Refused["ok"] = false;
			Refused["version"] = -1;
			Refused["next"] = bNext;
			Refused["evaluated"] = false;
			Refused["error"] = std::string("opts.graph (or a graph-mode opts.job) is required so the Output Setting node can be evaluated");
			return sol::make_object(L, Refused);
		}
		const int32 Version = UMovieGraphBlueprintLibrary::ResolveVersionNumber(Params, bNext);
		sol::table Result = L.create_table();
		Result["ok"] = Version >= 0;
		Result["version"] = Version;
		Result["next"] = bNext;
		Result["evaluated"] = Eval.Evaluated.IsValid();
		if (Version < 0)
		{
			Result["error"] = std::string("version could not be resolved from the output directory");
		}
		Session.Log(FString::Printf(TEXT("[OK] mrg_resolve_version -> %d"), Version));
		return sol::make_object(L, Result);
	});

	// mrg_pipeline_status()
	Lua.set_function("mrg_pipeline_status", [&Session](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Note;
		bool bLegacy = false;
		UMovieGraphPipeline* Pipeline = FindActiveGraphPipeline(Note, bLegacy);
		if (!Pipeline)
		{
			sol::table Idle = L.create_table();
			Idle["active"] = false;
			Idle["ok"] = true;
			Idle["note"] = ToStd(Note);
			if (bLegacy) Idle["pipeline_type"] = std::string("legacy");
			UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
			Idle["is_rendering"] = Subsystem ? Subsystem->IsRendering() : false;
			Session.Log(FString::Printf(TEXT("[OK] mrg_pipeline_status -> inactive (%s)"), *Note));
			return sol::make_object(L, Idle);
		}
		sol::table Status = NSAIMovieRenderGraph::BuildGraphPipelineStatus(L, Pipeline);
		Status["ok"] = true;
		Status["is_rendering"] = true;
		Session.Log(FString::Printf(TEXT("[OK] mrg_pipeline_status -> %s"), *NeoLuaEnum::ToString(Pipeline->GetPipelineState())));
		return sol::make_object(L, Status);
	});

	// mrg_request_shutdown(opts?)
	Lua.set_function("mrg_request_shutdown", [&Session](sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UMoviePipelineQueueSubsystem* Subsystem = GetMRQSubsystem();
		if (!Subsystem) return MRGFail(L, Session, TEXT("mrg_request_shutdown"), TEXT("Movie Pipeline subsystem not available"));
		if (!Subsystem->IsRendering()) return MRGFail(L, Session, TEXT("mrg_request_shutdown"), TEXT("no render is in progress"));
		UMoviePipelineExecutorBase* Executor = Subsystem->GetActiveExecutor();
		UMoviePipelineBase* Pipeline = Executor ? GetActiveMoviePipeline(Executor) : nullptr;
		if (!Pipeline) return MRGFail(L, Session, TEXT("mrg_request_shutdown"), TEXT("executor has no active pipeline yet (PIE still starting); retry or use mrq_cancel_render"));
		if (Pipeline->IsShutdownRequested())
		{
			Session.Log(TEXT("[OK] mrg_request_shutdown -> already requested"));
			return sol::make_object(L, true);
		}
		const bool bIsError = OptsIn.has_value() ? OptsIn->get_or("error", false) : false;
		Pipeline->RequestShutdown(bIsError);
		Session.Log(FString::Printf(TEXT("[OK] mrg_request_shutdown -> requested (error=%s, pipeline=%s)"), bIsError ? TEXT("true") : TEXT("false"), *Pipeline->GetClass()->GetName()));
		return sol::make_object(L, true);
	});
}

namespace NSAIMovieRenderGraphExtension
{
	const TArray<FLuaFunctionDoc>& GetMovieRenderGraphLuaDocs()
	{
		return MovieRenderGraphDocs;
	}

	void BindMovieRenderGraphLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindMovieRenderGraphGlobals(Lua, Session);
	}
}

#undef LOCTEXT_NAMESPACE

#endif
