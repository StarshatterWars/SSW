// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// Helpers shared between LuaBinding_MovieRenderQueue.cpp (queue/job/config/graph
// CRUD) and LuaBinding_MovieRenderGraph.cpp (graph evaluation, resolution
// queries, pipeline status). Both translation units live in
// NSAI_MovieRenderPipeline_Integration; nothing here is exported.

#pragma once

#ifndef WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#define WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION 0
#endif
#if WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include <sol/sol.hpp>

struct FLuaSessionData;
class UMoviePipelineQueueSubsystem;
class UMoviePipelineExecutorBase;
class UMoviePipelineBase;
class UMoviePipelineExecutorJob;
class UMovieGraphConfig;
class UMovieGraphNode;
class UMovieGraphPipeline;
class UWorld;

namespace NSAIMovieRenderQueueShared
{
	/** Editor-only queue subsystem, nullptr without GEditor. */
	UMoviePipelineQueueSubsystem* GetMRQSubsystem();

	/** First editor world (falls back to any engine world). */
	UWorld* ResolveMRQDefaultMapWorld();

	/** Resolve a UMovieGraphNode subclass by exact (with/without U prefix) or partial name. */
	UClass* ResolveMovieGraphNodeClass(const FString& InClassName);

	/** Save the package that owns Asset after the transparent edit gate. */
	bool SaveMRQObjectPackage(UObject* Asset, FLuaSessionData& Session, const TCHAR* Context);

	/** Node info table: id, class, disabled, pins, script_tags. */
	sol::table BuildMovieGraphNodeInfo(sol::state_view& Lua, UMovieGraphNode* Node);

	/** "input", "output", or a node GUID (DigitsWithHyphens, case-insensitive). */
	UMovieGraphNode* FindMovieGraphNodeById(UMovieGraphConfig* Graph, const FString& NodeId);

	/**
	 * Resolve a Lua pin label against one side of a node. An exact label wins. When the
	 * node has no pin with that label but exactly one branch pin on that side and that
	 * pin is unlabelled, the request maps onto it: UMovieGraphSettingNode exposes a single
	 * NAME_None branch pin per direction (MovieGraphNode.cpp:666-678, identical 5.6-5.8),
	 * so "Globals" on a setting node resolves to its only pin instead of failing in
	 * UMovieGraphConfig::AddLabeledEdge (MovieGraphConfig.cpp:695-703). Returns the label
	 * to hand the engine; bOutMapped is true when the alias was used. An empty Requested
	 * string always means NAME_None.
	 */
	FName ResolveMovieGraphPinLabel(const UMovieGraphNode* Node, const FString& Requested, bool bOutputPin, bool& bOutMapped);
	/**
	 * Connects From.FromLabel -> To.ToLabel and returns whether the edge exists afterwards.
	 * UMovieGraphConfig::AddLabeledEdge's return value is "a previous edge was broken"
	 * (MovieGraphConfig.cpp:683-742), so a first, successful connection reports false there.
	 */
	bool AddLabeledEdgeChecked(UMovieGraphConfig* Graph, UMovieGraphNode* FromNode, const FName& FromLabel, UMovieGraphNode* ToNode, const FName& ToLabel);

	/**
	 * Reads the protected UMoviePipelineLinearExecutorBase::ActiveMoviePipeline
	 * through reflection (MoviePipelineLinearExecutor.h:61). Returns nullptr for
	 * non-linear executors or when nothing is rendering.
	 */
	UMoviePipelineBase* GetActiveMoviePipeline(UMoviePipelineExecutorBase* Executor);
}

namespace NSAIMovieRenderGraph
{
	/** Adds the graph-handle methods (evaluate, resolution, variables, ...) to an existing mrq_open_graph handle. */
	void ExtendGraphHandle(sol::state_view& Lua, sol::table& GraphHandle, TWeakObjectPtr<UMovieGraphConfig> WeakGraph, FLuaSessionData& Session);

	/** Adds job:output_directory / job:evaluate to an existing job handle. */
	void ExtendJobHandle(sol::state_view& Lua, sol::table& JobHandle, TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob, FLuaSessionData& Session);

	/**
	 * One status table for a live graph pipeline, built from UMovieGraphBlueprintLibrary
	 * (MovieGraphBlueprintLibrary.h:132-291). Used by both mrg_pipeline_status and the
	 * graph branch of mrq_render_progress so the two never diverge.
	 */
	sol::table BuildGraphPipelineStatus(sol::state_view& Lua, UMovieGraphPipeline* Pipeline);
}

#endif
