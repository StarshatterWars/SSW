#ifndef WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION
#define WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION 0
#endif
#if WITH_NSAI_MOVIERENDERPIPELINE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// NeoStack.MovieRenderGraph.* — native coverage for the Movie Render Graph
// verbs. Every test is self-seeding (transient package fixtures) and warns
// instead of failing when a live pipeline or the 5.6+ resolution API is absent.

#include "MovieRenderPipelineExtensionBinding.h"
#include "MovieRenderGraphBinding.h"
#include "MovieRenderQueueShared.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeExit.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphBlueprintLibrary.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/MovieGraphFilenameResolveParams.h"
#include "Graph/MovieGraphNamedResolution.h"
#include "Graph/MovieGraphProjectSettings.h"
#include "Graph/MovieGraphCommon.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"

#include <sol/sol.hpp>

namespace
{
	constexpr EAutomationTestFlags NSAIMRGTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Transient graph with one GlobalOutputSetting node wired into the Output node's Globals pin. */
	struct FMRGGraphFixture
	{
		TStrongObjectPtr<UPackage> Package;
		TStrongObjectPtr<UMovieGraphConfig> Graph;
		UMovieGraphGlobalOutputSettingNode* OutputSetting = nullptr;

		bool Build(FAutomationTestBase& Test, int32 ResX, int32 ResY, bool bWire = true)
		{
			const FString PackageName = FString::Printf(TEXT("/Temp/NeoStackMRGFixture_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			Package.Reset(CreatePackage(*PackageName));
			Package->SetFlags(RF_Transient);
			Graph.Reset(NewObject<UMovieGraphConfig>(Package.Get(), TEXT("Graph"), RF_Transactional | RF_Transient));
			if (!Graph)
			{
				Test.AddError(TEXT("NewObject<UMovieGraphConfig> failed"));
				return false;
			}
			UMovieGraphNode* Node = Graph->CreateNodeByClass(UMovieGraphGlobalOutputSettingNode::StaticClass());
			OutputSetting = Cast<UMovieGraphGlobalOutputSettingNode>(Node);
			if (!OutputSetting)
			{
				Test.AddError(TEXT("CreateNodeByClass(UMovieGraphGlobalOutputSettingNode) failed"));
				return false;
			}
			OutputSetting->bOverride_OutputResolution = 1;
			OutputSetting->OutputResolution = UMovieGraphBlueprintLibrary::NamedResolutionFromSize(ResX, ResY);
			OutputSetting->bOverride_OutputFrameRate = 1;
			OutputSetting->OutputFrameRate = FFrameRate(30, 1);
			if (!bWire)
			{
				return true;
			}
			// A setting node's only output pin is an unlabelled branch pin (UMovieGraphSettingNode::GetOutputPinProperties,
			// MovieGraphNode.cpp:673-678, identical on 5.6/5.7/5.8); only the Output node has a pin labelled "Globals".
			if (!NSAIMovieRenderQueueShared::AddLabeledEdgeChecked(Graph.Get(), OutputSetting, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName))
			{
				Test.AddError(TEXT("AddLabeledEdge(setting.<unlabelled> -> output.Globals) failed"));
				return false;
			}
			return true;
		}

		void Cleanup()
		{
			Graph.Reset();
			if (Package)
			{
				Package->SetDirtyFlag(false);
				Package.Reset();
			}
		}
	};

	struct FMRGLuaHarness
	{
		sol::state Lua;
		FLuaSessionData Session;
		FMRGLuaHarness()
		{
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIMovieRenderPipelineExtension::BindMovieRenderPipelineLua(Lua, Session);
			NSAIMovieRenderGraphExtension::BindMovieRenderGraphLua(Lua, Session);
		}
		bool Run(FAutomationTestBase& Test, const TCHAR* Stage, const char* Code)
		{
			const int32 TraceStart = Session.Trace.Num();
			auto R = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!R.valid())
			{
				sol::error E = R;
				Test.AddError(FString::Printf(TEXT("%s: %s"), Stage, UTF8_TO_TCHAR(E.what())));
				for (int32 I = FMath::Max(TraceStart, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I)
				{
					Test.AddError(Session.Trace[I]);
				}
				return false;
			}
			return true;
		}
	};
}

// ─── NamedResolutions ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGNamedResolutionsTest, "NeoStack.MovieRenderGraph.NamedResolutions", NSAIMRGTestFlags)
bool FNSAIMRGNamedResolutionsTest::RunTest(const FString& Parameters)
{
	const UMovieGraphProjectSettings* Settings = GetDefault<UMovieGraphProjectSettings>();
	if (!Settings)
	{
		AddError(TEXT("UMovieGraphProjectSettings CDO unavailable"));
		return false;
	}
	TestTrue(TEXT("project ships at least one named resolution"), Settings->DefaultNamedResolutions.Num() > 0);
	for (const FMovieGraphNamedResolution& Res : Settings->DefaultNamedResolutions)
	{
		TestTrue(*FString::Printf(TEXT("IsNamedResolutionValid(%s)"), *Res.ProfileName.ToString()), UMovieGraphBlueprintLibrary::IsNamedResolutionValid(Res.ProfileName));
		const FMovieGraphNamedResolution Round = UMovieGraphBlueprintLibrary::NamedResolutionFromProfile(Res.ProfileName);
		TestEqual(*FString::Printf(TEXT("%s round-trips X"), *Res.ProfileName.ToString()), Round.Resolution.X, Res.Resolution.X);
		TestEqual(*FString::Printf(TEXT("%s round-trips Y"), *Res.ProfileName.ToString()), Round.Resolution.Y, Res.Resolution.Y);
	}
	// Unknown profile: only the validity probe is called (NamedResolutionFromProfile would throw a Kismet exception).
	const FName Unknown(TEXT("NeoStack_NoSuchProfile"));
	TestFalse(TEXT("unknown profile reported invalid"), UMovieGraphBlueprintLibrary::IsNamedResolutionValid(Unknown));
	const FMovieGraphNamedResolution Custom = UMovieGraphBlueprintLibrary::NamedResolutionFromSize(1280, 720);
	TestEqual(TEXT("NamedResolutionFromSize profile"), Custom.ProfileName, FMovieGraphNamedResolution::CustomEntryName);
	TestEqual(TEXT("NamedResolutionFromSize X"), Custom.Resolution.X, 1280);
	TestEqual(TEXT("NamedResolutionFromSize Y"), Custom.Resolution.Y, 720);

	// Lua surface: default profile appears and unknown profile returns valid=false without raising.
	FMRGLuaHarness H;
	if (!H.Run(*this, TEXT("mrg_named_resolutions"), R"lua(
		local r = mrg_named_resolutions()
		assert(type(r) == "table" and r.count > 0, "named resolutions listed")
		local found = false
		for _, item in ipairs(r.items) do
			if item.profile == r.default_profile then found = true end
		end
		assert(found, "default profile is part of the list")
		local bad = mrg_named_resolution("NeoStack_NoSuchProfile")
		assert(bad.valid == false, "unknown profile is invalid")
		local custom = mrg_named_resolution({width = 320, height = 180})
		assert(custom.valid == true and custom.width == 320 and custom.height == 180, "custom size")
		local err = mrg_named_resolution({width = 0, height = 10})
		assert(err.ok == false, "zero size refused")
	)lua")) return false;
	return true;
}

// ─── EvaluateTransientGraph ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGEvaluateTransientGraphTest, "NeoStack.MovieRenderGraph.EvaluateTransientGraph", NSAIMRGTestFlags)
bool FNSAIMRGEvaluateTransientGraphTest::RunTest(const FString& Parameters)
{
	// The fixture has no render layer on purpose; CreateFlattenedGraph reports that as an error.
	AddExpectedError(TEXT("one or more render layer node\\(s\\) must be present"), EAutomationExpectedErrorFlags::Contains, 0);
	FMRGGraphFixture Fixture;
	ON_SCOPE_EXIT { Fixture.Cleanup(); };
	if (!Fixture.Build(*this, 1280, 720)) return false;

	TStrongObjectPtr<UMoviePipelineQueue> Queue(NewObject<UMoviePipelineQueue>(GetTransientPackage(), NAME_None, RF_Transient));
	UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
	if (!Job) { AddError(TEXT("AllocateNewJob failed")); return false; }
	Job->SetGraphPreset(Fixture.Graph.Get(), true);

	FMovieGraphTraversalContext Context;
	Context.ShotIndex = 0;
	Context.ShotCount = 1;
	Context.Job = Job;
	Context.RootGraph = Fixture.Graph.Get();
	FString Error;
	TStrongObjectPtr<UMovieGraphEvaluatedConfig> Evaluated(Fixture.Graph->CreateFlattenedGraph(Context, Error));
	if (!Evaluated)
	{
		AddError(FString::Printf(TEXT("CreateFlattenedGraph failed: %s"), *Error));
		return false;
	}
	TestTrue(TEXT("Globals branch evaluated"), Evaluated->GetBranchNames().Contains(UMovieGraphNode::GlobalsPinName));
	UMovieGraphGlobalOutputSettingNode* Setting = Evaluated->GetSettingForBranch<UMovieGraphGlobalOutputSettingNode>(UMovieGraphNode::GlobalsPinName, true);
	if (!Setting) { AddError(TEXT("no output setting on Globals")); return false; }
	TestFalse(TEXT("evaluated setting is an instance, not the CDO"), Setting->HasAnyFlags(RF_ClassDefaultObject));
	TestEqual(TEXT("evaluated resolution X"), Setting->OutputResolution.Resolution.X, 1280);
	const FFrameRate Effective = UMovieGraphBlueprintLibrary::GetEffectiveFrameRate(Setting, FFrameRate(24, 1));
	TestEqual(TEXT("GetEffectiveFrameRate honours override"), Effective.Numerator, 30);
	Setting->bOverride_OutputFrameRate = 0;
	TestEqual(TEXT("GetEffectiveFrameRate falls back to default"), UMovieGraphBlueprintLibrary::GetEffectiveFrameRate(Setting, FFrameRate(24, 1)).Numerator, 24);
	Setting->bOverride_OutputFrameRate = 1;

#if !UE_VERSION_OLDER_THAN(5, 6, 0)
	const FIntPoint Desired = UMovieGraphBlueprintLibrary::GetDesiredOutputResolution(Evaluated.Get(), 0.0f);
	TestEqual(TEXT("GetDesiredOutputResolution X"), Desired.X, 1280);
	TestEqual(TEXT("GetDesiredOutputResolution Y"), Desired.Y, 720);
	const FIntPoint Overscanned = UMovieGraphBlueprintLibrary::GetOverscannedResolution(Evaluated.Get(), 0.1f, 0.0f);
	TestTrue(TEXT("overscanned X > desired"), Overscanned.X > Desired.X);
	TestTrue(TEXT("overscanned Y > desired"), Overscanned.Y > Desired.Y);
	const FIntRect Crop = UMovieGraphBlueprintLibrary::GetOverscanCropRectangle(Evaluated.Get(), 0.1f, 0.0f);
	TestEqual(TEXT("crop width == desired"), Crop.Width(), Desired.X);
	TestEqual(TEXT("crop height == desired"), Crop.Height(), Desired.Y);
#else
	AddWarning(TEXT("Not exercised: resolution queries require UE 5.6"));
#endif

	// Lua surface over the same fixture (transient job path).
	FMRGLuaHarness H;
	H.Lua["graph_path"] = NeoLuaStr::ToStdString(Fixture.Graph->GetPathName());
	if (!H.Run(*this, TEXT("graph:evaluate"), R"lua(
		local graph = assert(mrq_open_graph(graph_path), "open transient graph")
		local ev = graph:evaluate({overscan = 0.1})
		assert(ev.ok == true, "evaluate ok: " .. tostring(ev.error))
		local has_globals = false
		for _, b in ipairs(ev.branches) do if b == "Globals" then has_globals = true end end
		assert(has_globals, "branches contain Globals")
		assert(ev.output.resolution.width == 1280 and ev.output.resolution.height == 720, "resolution")
		assert(ev.output.frame_rate.numerator == 30, "frame rate override")
		assert(ev.job_is_transient == true, "transient job used")
		local out = graph:output_settings()
		assert(out.desired.width == 1280, "output_settings desired")
		local res = graph:resolution({overscan = 0.1})
		if res.ok then
			assert(res.overscanned.width > 1280, "overscanned")
			assert(res.crop_rect.width == 1280, "crop")
		else
			assert(res.supported == false, "5.5 reports unsupported")
		end
		local branches = graph:branches()
		assert(#branches >= 1, "branches listed")
		local dir = graph:output_directory()
		assert(type(dir) == "string", "output_directory string")
	)lua")) return false;
	return true;
}

// ─── NodePropertyUndoRedo ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGNodePropertyUndoRedoTest, "NeoStack.MovieRenderGraph.NodePropertyUndoRedo", NSAIMRGTestFlags)
bool FNSAIMRGNodePropertyUndoRedoTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: requires the editor transaction buffer"));
		return true;
	}
	if (GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: a transaction is already active"));
		return true;
	}
	FMRGGraphFixture Fixture;
	ON_SCOPE_EXIT { Fixture.Cleanup(); };
	if (!Fixture.Build(*this, 640, 360)) return false;

	UMovieGraphGlobalOutputSettingNode* Node = Fixture.OutputSetting;
	TestEqual(TEXT("bOverride_OutputDirectory starts off"), static_cast<int32>(Node->bOverride_OutputDirectory), 0);
	const FString InitialDirectory = Node->OutputDirectory.Path; // "{project_dir}/Saved/MovieRenders/" (MovieGraphGlobalOutputSettingNode.cpp:26)
	const int32 InitialZeroPad = Node->ZeroPadFrameNumbers;

	FMRGLuaHarness H;
	H.Lua["graph_path"] = NeoLuaStr::ToStdString(Fixture.Graph->GetPathName());
	H.Lua["node_id"] = NeoLuaStr::ToStdString(Node->GetGuid().ToString(EGuidFormats::DigitsWithHyphens));
	if (!H.Run(*this, TEXT("set_node_property"), R"lua(
		graph = assert(mrq_open_graph(graph_path))
		-- refusal: unknown property leaves the node untouched
		local bad = graph:set_node_property(node_id, "NoSuchProperty", "x")
		assert(type(bad) == "table" and bad.ok == false, "unknown property refused")
		-- refusal: bad export text for a struct
		local bad2 = graph:set_node_property(node_id, "OutputResolution", "not-a-struct")
		assert(type(bad2) == "table" and bad2.ok == false, "bad export text refused")
		assert(graph:set_node_property(node_id, "OutputDirectory", '(Path="C:/NeoStackMRGTest/Out")') == true, "set OutputDirectory")
		assert(graph:get_node_property(node_id, "bOverride_OutputDirectory") == "True", "override flag flipped")
		assert(graph:set_node_property(node_id, "ZeroPadFrameNumbers", 6) == true, "set number")
		assert(graph:get_node_property(node_id, "ZeroPadFrameNumbers") == "6", "number readback")
	)lua")) return false;

	TestEqual(TEXT("OutputDirectory written"), Node->OutputDirectory.Path, FString(TEXT("C:/NeoStackMRGTest/Out")));
	TestEqual(TEXT("bOverride_OutputDirectory on"), static_cast<int32>(Node->bOverride_OutputDirectory), 1);
	TestEqual(TEXT("ZeroPadFrameNumbers"), Node->ZeroPadFrameNumbers, 6);
	TestEqual(TEXT("bOverride_ZeroPadFrameNumbers on"), static_cast<int32>(Node->bOverride_ZeroPadFrameNumbers), 1);

	// Two transactions were recorded (OutputDirectory, ZeroPadFrameNumbers); undo both.
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo #1 restores ZeroPadFrameNumbers override"), static_cast<int32>(Node->bOverride_ZeroPadFrameNumbers), 0);
	TestEqual(TEXT("undo #1 restores ZeroPadFrameNumbers"), Node->ZeroPadFrameNumbers, InitialZeroPad);
	GEditor->UndoTransaction();
	TestEqual(TEXT("undo #2 restores OutputDirectory"), Node->OutputDirectory.Path, InitialDirectory);
	TestEqual(TEXT("undo #2 restores bOverride_OutputDirectory"), static_cast<int32>(Node->bOverride_OutputDirectory), 0);
	GEditor->RedoTransaction();
	TestEqual(TEXT("redo re-applies OutputDirectory"), Node->OutputDirectory.Path, FString(TEXT("C:/NeoStackMRGTest/Out")));
	TestEqual(TEXT("redo re-applies override"), static_cast<int32>(Node->bOverride_OutputDirectory), 1);
	GEditor->RedoTransaction();
	TestEqual(TEXT("redo #2 re-applies ZeroPadFrameNumbers"), Node->ZeroPadFrameNumbers, 6);
	// Leave the buffer as we found it.
	GEditor->UndoTransaction();
	GEditor->UndoTransaction();
	return true;
}

// ─── SetVariableValidateBeforeMutate ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGSetVariableTest, "NeoStack.MovieRenderGraph.SetVariableValidateBeforeMutate", NSAIMRGTestFlags)
bool FNSAIMRGSetVariableTest::RunTest(const FString& Parameters)
{
	FMRGGraphFixture Fixture;
	ON_SCOPE_EXIT { Fixture.Cleanup(); };
	if (!Fixture.Build(*this, 640, 360)) return false;

	UMovieGraphVariable* FloatVar = Fixture.Graph->AddVariable(TEXT("NSAIFloat"));
	if (!FloatVar) { AddError(TEXT("AddVariable failed")); return false; }
	FloatVar->SetValueType(EMovieGraphValueType::Float);
	TestTrue(TEXT("seed float"), FloatVar->SetValueSerializedString(TEXT("1.5")));
	UMovieGraphVariable* BoolVar = Fixture.Graph->AddVariable(TEXT("NSAIBool"));
	if (!BoolVar) { AddError(TEXT("AddVariable bool failed")); return false; }
	BoolVar->SetValueType(EMovieGraphValueType::Bool);

	TArray<UMovieGraphVariable*> Globals;
	for (UMovieGraphVariable* V : Fixture.Graph->GetVariables(true))
	{
		if (V && V->IsGlobal()) Globals.Add(V);
	}

	FMRGLuaHarness H;
	H.Lua["graph_path"] = NeoLuaStr::ToStdString(Fixture.Graph->GetPathName());
	H.Lua["float_name"] = NeoLuaStr::ToStdString(FloatVar->GetMemberName());
	H.Lua["bool_name"] = NeoLuaStr::ToStdString(BoolVar->GetMemberName());
	H.Lua["global_name"] = Globals.Num() > 0 ? NeoLuaStr::ToStdString(Globals[0]->GetMemberName()) : std::string("");
	if (!H.Run(*this, TEXT("set_variable"), R"lua(
		local graph = assert(mrq_open_graph(graph_path))
		local info = graph:get_variable(float_name)
		assert(info and info.type == "Float" and info.is_global == false, "float variable info")
		assert(graph:set_variable(float_name, 2.25) == true, "set float")
		local function near(v, want) local n = tonumber(v) return n ~= nil and math.abs(n - want) < 1e-4 end
		assert(near(graph:get_variable(float_name).value, 2.25), "float readback: " .. tostring(graph:get_variable(float_name).value))
		local bad = graph:set_variable(float_name, "not a number")
		assert(type(bad) == "table" and bad.ok == false, "type mismatch refused")
		assert(near(graph:get_variable(float_name).value, 2.25), "previous value survives refusal")
		local bad_bool = graph:set_variable(float_name, true)
		assert(type(bad_bool) == "table" and bad_bool.ok == false, "bool into float refused")
		assert(graph:set_variable(bool_name, true) == true, "set bool")
		assert(graph:get_variable(bool_name).value == "True", "bool readback")
		local unknown = graph:set_variable("NSAI_NoSuchVariable", 1)
		assert(type(unknown) == "table" and unknown.ok == false, "unknown refused")
		if global_name ~= "" then
			local g = graph:set_variable(global_name, "x")
			assert(type(g) == "table" and g.ok == false, "global refused")
		end
	)lua")) return false;
	// FPropertyBag exports floats through LexToString -> "%f" (Core/Public/Templates/UnrealTypeTraits.h:115), so compare numerically.
	TestEqual(TEXT("float value written"), FCString::Atof(*FloatVar->GetValueSerializedString()), 2.25f, 1e-4f);
	if (Globals.Num() == 0)
	{
		AddWarning(TEXT("Not exercised: graph exposes no global variables to refuse"));
	}
	return true;
}

// ─── PipelineStatusIdle ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGPipelineStatusIdleTest, "NeoStack.MovieRenderGraph.PipelineStatusIdle", NSAIMRGTestFlags)
bool FNSAIMRGPipelineStatusIdleTest::RunTest(const FString& Parameters)
{
	UMoviePipelineQueueSubsystem* Subsystem = NSAIMovieRenderQueueShared::GetMRQSubsystem();
	if (Subsystem && Subsystem->IsRendering())
	{
		AddWarning(TEXT("Not exercised: a render is in progress; idle path cannot be asserted"));
		return true;
	}
	FMRGLuaHarness H;
	if (!H.Run(*this, TEXT("idle status"), R"lua(
		local s = mrg_pipeline_status()
		assert(type(s) == "table" and s.active == false, "inactive when idle")
		assert(type(s.note) == "string", "note present")
		local r = mrg_request_shutdown()
		assert(type(r) == "table" and r.ok == false, "shutdown refused when idle")
		local sup = mrg_support()
		assert(sup.ok == true and sup.available == true and type(sup.features) == "table", "support probe")
	)lua")) return false;
	return true;
}

// ─── ResolveFormat ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGResolveFormatTest, "NeoStack.MovieRenderGraph.ResolveFormat", NSAIMRGTestFlags)
bool FNSAIMRGResolveFormatTest::RunTest(const FString& Parameters)
{
	FMovieGraphFilenameResolveParams Params;
	Params.RootFrameNumber = 7;
	Params.ZeroPadFrameNumberCount = 4;
	Params.InitializationTime = FDateTime::UtcNow();
	Params.Job = nullptr;
	FMovieGraphResolveArgs Args;
	const FString Resolved = UMovieGraphBlueprintLibrary::ResolveFilenameFormatArguments(TEXT("{sequence_name}_{frame_number}_{unknown_token}"), Params, Args);
	TestTrue(TEXT("resolved string returned"), !Resolved.IsEmpty());
	TestTrue(TEXT("frame_number argument present"), Args.FilenameArguments.Contains(TEXT("frame_number")));
	TestTrue(TEXT("frame number padded"), Resolved.Contains(TEXT("0007")));
#if !UE_VERSION_OLDER_THAN(5, 7, 0)
	FMovieGraphResolveArgs Args2;
	const FString Plain = UMovieGraphBlueprintLibrary::ResolveFormatArguments(TEXT("{frame_number}"), Params, Args2);
	TestEqual(TEXT("ResolveFormatArguments frame_number"), Plain, FString(TEXT("0007")));
#else
	AddWarning(TEXT("Not exercised: ResolveFormatArguments requires UE 5.7"));
#endif

	FMRGGraphFixture Fixture;
	ON_SCOPE_EXIT { Fixture.Cleanup(); };
	if (!Fixture.Build(*this, 320, 180)) return false;
	FMRGLuaHarness H;
	H.Lua["graph_path"] = NeoLuaStr::ToStdString(Fixture.Graph->GetPathName());
	if (!H.Run(*this, TEXT("mrg_resolve_format"), R"lua(
		local r = mrg_resolve_format("{sequence_name}_{frame_number}", {root_frame = 12, zero_pad = 5})
		assert(r.ok == true and type(r.resolved) == "string", "resolve ok")
		assert(r.arguments.frame_number == "00012", "frame_number argument: " .. tostring(r.arguments.frame_number))
		local plain = mrg_resolve_format("{frame_number}", {root_frame = 3, zero_pad = 2, as_path = false})
		assert(plain.ok == true, "as_path=false ok")
		local with_graph = mrg_resolve_format("{frame_number}", {graph = graph_path, root_frame = 1})
		assert(with_graph.ok == true and with_graph.evaluated == true, "graph evaluated for tokens")
		local v = mrg_resolve_version({graph = graph_path})
		assert(type(v) == "table" and type(v.version) == "number", "version resolved to a number")
		local none = mrg_resolve_version({})
		assert(none.version == -1 and none.ok == false, "no graph -> refused before the engine call")
		local missing = mrg_resolve_format("{x}", {graph = "/Game/_BindingTests/NSAI_NoSuchGraph"})
		assert(missing.ok == false, "missing graph refused")
	)lua")) return false;
	return true;
}

// ─── PinLabelAlias ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMRGPinLabelAliasTest, "NeoStack.MovieRenderGraph.PinLabelAlias", NSAIMRGTestFlags)
bool FNSAIMRGPinLabelAliasTest::RunTest(const FString& Parameters)
{
	FMRGGraphFixture Fixture;
	ON_SCOPE_EXIT { Fixture.Cleanup(); };
	if (!Fixture.Build(*this, 640, 360, /*bWire=*/false)) return false;

	// Engine truth: the setting node has exactly one output pin and it is an unlabelled branch pin.
	TestEqual(TEXT("setting node has one output pin"), Fixture.OutputSetting->GetOutputPins().Num(), 1);
	TestTrue(TEXT("setting output pin is a branch"), Fixture.OutputSetting->GetOutputPins()[0]->Properties.bIsBranch);
	TestTrue(TEXT("setting output pin is unlabelled"), Fixture.OutputSetting->GetOutputPins()[0]->Properties.Label.IsNone());
	TestNull(TEXT("engine has no 'Globals' output pin on the setting node"), Fixture.OutputSetting->GetOutputPin(UMovieGraphNode::GlobalsPinName));
	TestNotNull(TEXT("Output node has the Globals input pin"), Fixture.Graph->GetOutputNode()->GetInputPin(UMovieGraphNode::GlobalsPinName));

	bool bMapped = false;
	TestTrue(TEXT("'Globals' on the setting node maps to NAME_None"), NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(Fixture.OutputSetting, TEXT("Globals"), true, bMapped).IsNone());
	TestTrue(TEXT("alias reported"), bMapped);
	TestTrue(TEXT("'' on the setting node is NAME_None without alias"), NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(Fixture.OutputSetting, FString(), true, bMapped).IsNone());
	TestFalse(TEXT("no alias for an empty request"), bMapped);
	TestTrue(TEXT("'Globals' on the Output node stays exact"), NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(Fixture.Graph->GetOutputNode(), TEXT("Globals"), false, bMapped) == UMovieGraphNode::GlobalsPinName);
	TestFalse(TEXT("exact match is not an alias"), bMapped);
	TestTrue(TEXT("unknown label on a node with labelled pins is passed through"), NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(Fixture.Graph->GetOutputNode(), TEXT("NoSuchPin"), false, bMapped) == FName(TEXT("NoSuchPin")));
	TestFalse(TEXT("pass-through is not an alias"), bMapped);
	TestTrue(TEXT("AddLabeledEdge with the resolved labels wires the setting"), NSAIMovieRenderQueueShared::AddLabeledEdgeChecked(Fixture.Graph.Get(), Fixture.OutputSetting, NSAIMovieRenderQueueShared::ResolveMovieGraphPinLabel(Fixture.OutputSetting, TEXT("Globals"), true, bMapped), Fixture.Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName));
	TestTrue(TEXT("RemoveLabeledEdge with the resolved labels unwires it"), Fixture.Graph->RemoveLabeledEdge(Fixture.OutputSetting, NAME_None, Fixture.Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName));

	// Lua surface: connect with the friendly alias, evaluate, disconnect, insert_after on the alias (5.8).
	FMRGLuaHarness H;
	H.Lua["graph_path"] = NeoLuaStr::ToStdString(Fixture.Graph->GetPathName());
	H.Lua["setting_id"] = NeoLuaStr::ToStdString(Fixture.OutputSetting->GetGuid().ToString(EGuidFormats::DigitsWithHyphens));
	if (!H.Run(*this, TEXT("graph:connect alias"), R"lua(
		local graph = assert(mrq_open_graph(graph_path), "open transient graph")
		assert(graph:connect(setting_id, "Globals", "output", "Globals") == true, "connect with the Globals alias")
		local ev = graph:evaluate()
		assert(ev.ok == true, "evaluate ok: " .. tostring(ev.error))
		assert(ev.output.is_cdo == false, "setting reaches the Globals branch")
		assert(ev.output.resolution.width == 640, "resolution follows the wired setting: " .. tostring(ev.output.resolution.width))
		assert(graph:disconnect(setting_id, "Globals", "output", "Globals") == true, "disconnect with the alias")
		assert(graph:connect(setting_id, "", "output", "Globals") == true, "connect with the engine label (empty)")
		local inserted = graph:insert_after(setting_id, "GlobalGameOverrides", "Globals")
		if inserted.supported == false then
			assert(inserted.ok == false, "insert_after unsupported below 5.8")
		else
			assert(type(inserted.id) == "string", "insert_after on the alias: " .. tostring(inserted.error))
			local ev2 = graph:evaluate()
			assert(ev2.ok == true and ev2.output.resolution.width == 640, "setting still upstream after insert_after")
			assert(graph:remove_node(inserted.id) == true, "remove inserted node")
		end
		local bad = graph:connect(setting_id, "Globals", "output", "NoSuchBranch")
		assert(bad == false, "unknown Output pin still refused")
	)lua")) return false;
	return true;
}

#endif
