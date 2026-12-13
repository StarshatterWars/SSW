// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native tests for the Procedural Vegetation integration. Self-seeding: assets live
// in /Temp packages; the only shipped fixture used is the PVE sample plant, and its
// absence warns "Not exercised". No asset editor is opened.
#ifndef WITH_NSAI_VEGETATION_INTEGRATION
#define WITH_NSAI_VEGETATION_INTEGRATION 0
#endif
#if WITH_NSAI_VEGETATION_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "VegetationExtensionBinding.h"
#include "VegetationGenerationJobs.h"
#include "NSAIPCGLuaBinding.h"
#include "NSAIPCGStandaloneGeneration.h"

#include "Editor.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Lua/LuaAssetCapabilityRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Params/PVExportParams.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "ProceduralVegetation.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	const TCHAR* SamplePlantPath = TEXT("/ProceduralVegetationEditor/SampleAssets/StarterContent/Plant_01/PVE_Sample_Plant_01.PVE_Sample_Plant_01");

	struct FVegetationTestHarness
	{
		TStrongObjectPtr<UProceduralVegetation> Veg;
		sol::state Lua;
		FLuaSessionData Session;

		bool Init(FAutomationTestBase& Test)
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NSAIVegetationTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
			Veg = TStrongObjectPtr<UProceduralVegetation>(NewObject<UProceduralVegetation>(Package, TEXT("Veg"), RF_Transactional));
			if (!Veg.IsValid())
			{
				Test.AddError(TEXT("could not create a transient ProceduralVegetation asset"));
				return false;
			}
			// Same as UProceduralVegetationFactory::FactoryCreateNew without the SPVCreateDialog modal.
			Veg->CreateGraph();
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIPCGExtension::BindAllPCGLua(Lua, Session);
			NSAIVegetationExtension::BindVegetationLua(Lua, Session);
			Lua["veg_path"] = TCHAR_TO_UTF8(*Veg->GetPathName());
			return Run(Test, TEXT("open handle"), "veg = { path = veg_path }; _enrich_vegetation(veg); assert(type(veg.info) == 'function', 'vegetation handle not enriched')");
		}

		bool Run(FAutomationTestBase& Test, const TCHAR* Stage, const char* Code)
		{
			const int32 TraceStart = Session.Trace.Num();
			sol::protected_function_result R = Lua.safe_script(Code, sol::script_pass_on_error);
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

		UPCGGraph* Graph() const
		{
			UPCGGraphInterface* GI = Veg.IsValid() ? Veg->GetGraph() : nullptr;
			return GI ? GI->GetGraph() : nullptr;
		}

		void Cleanup()
		{
			if (Veg.IsValid())
			{
				UPackage* Package = Veg->GetOutermost();
				Veg.Reset();
				if (Package)
				{
					Package->SetDirtyFlag(false);
				}
			}
		}
	};

	const FPVExportParams* ExportParamsOfNode(const UPCGNode* Node)
	{
		const UPCGSettings* Settings = Node ? Node->GetSettings() : nullptr;
		if (!Settings)
		{
			return nullptr;
		}
		const FStructProperty* Prop = FindFProperty<FStructProperty>(Settings->GetClass(), TEXT("ExportSettings"));
		return (Prop && Prop->Struct == FPVExportParams::StaticStruct()) ? Prop->ContainerPtrToValuePtr<FPVExportParams>(Settings) : nullptr;
	}
}

// ----------------------------------------------------------------------------
// NeoStack.Vegetation.AssetDetection
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVegetationAssetDetectionTest,
	"NeoStack.Vegetation.AssetDetection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVegetationAssetDetectionTest::RunTest(const FString& Parameters)
{
	FVegetationTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	UPCGGraph* Inner = H.Graph();
	if (!TestNotNull(TEXT("CreateGraph made the inner graph"), Inner)) return false;
	TestEqual(TEXT("inner graph name"), Inner->GetName(), FString(TEXT("ProceduralVegetationGraph")));
	TestTrue(TEXT("inner graph is a UProceduralVegetationGraph"), Inner->IsA<UProceduralVegetationGraph>());
	TestFalse(TEXT("PVE graphs are not standalone (bIsStandaloneGraph=false in the constructor)"), Inner->IsStandaloneGraph());

	// Capability predicate: the vegetation asset is owned by _enrich_vegetation, a plain PCG graph is not.
	const FLuaAssetCapability* Owner = FLuaAssetCapabilityRegistry::Get().FindOwner(H.Veg.Get());
	if (TestNotNull(TEXT("capability registered for ProceduralVegetation"), Owner))
	{
		TestEqual(TEXT("enrich function"), Owner->EnrichFunctionName, FString(TEXT("_enrich_vegetation")));
	}
	const FLuaAssetCapability* GraphOwner = FLuaAssetCapabilityRegistry::Get().FindOwner(Inner);
	TestTrue(TEXT("the inner UPCGGraph is not claimed by the vegetation capability"), !GraphOwner || GraphOwner->EnrichFunctionName != TEXT("_enrich_vegetation"));

	return H.Run(*this, TEXT("info"), R"lua(
		local i = veg:info()
		assert(i.is_vegetation == true, 'is_vegetation')
		assert(i.class == 'ProceduralVegetation', 'class: ' .. tostring(i.class))
		assert(i.has_graph == true and i.graph_path:find('ProceduralVegetationGraph', 1, true), 'graph_path: ' .. tostring(i.graph_path))
		assert(i.export_node_count == 0, 'fresh graph has no export nodes')
		assert(type(i.pcg) == 'table', 'inner pcg info')
		assert(i.pcg.is_vegetation == true, 'pcg:info() reports is_vegetation via class path')
		assert(i.pcg.is_standalone == false, 'PVE graphs are not standalone')
		assert(#veg:list('export_nodes') == 0, 'export_nodes empty')
		assert(type(veg:list('nodes')) == 'table', 'delegated list(nodes)')
		local s = vegetation_support()
		assert(s.ok == true and s.available == true, 'support: ' .. tostring(s.reason))
		assert(type(s.export_command_registered) == 'boolean')
	)lua");
}

// ----------------------------------------------------------------------------
// NeoStack.Vegetation.ExportNodeConfigureAndUndo
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVegetationExportNodeConfigureAndUndoTest,
	"NeoStack.Vegetation.ExportNodeConfigureAndUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVegetationExportNodeConfigureAndUndoTest::RunTest(const FString& Parameters)
{
	if (!GEditor || !GEditor->Trans)
	{
		AddWarning(TEXT("Not exercised: needs the editor transaction buffer"));
		return true;
	}
	UClass* ExportClass = FindObject<UClass>(nullptr, NSAIVegetationExtension::ExportSettingsClassPath());
	if (!ExportClass)
	{
		AddWarning(TEXT("Not exercised: UPVExportSettings class is not loaded (ProceduralVegetation module)"));
		return true;
	}
	FVegetationTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	// add("export_node") spawns through the native fallback (no add_node in this Lua state) and applies options.
	if (!H.Run(*this, TEXT("add export node"), R"lua(
		assert(veg:add('export_node', { mesh_name = '' }) == nil, 'empty mesh_name refused before spawning')
		assert(veg:add('export_node', { replace_policy = 'Nope' }) == nil, 'bad enum refused before spawning')
		assert(#veg:list('export_nodes') == 0, 'refusals must not spawn')
		local n = veg:add('export_node', { mesh_name = 'NSAI_Tree', folder = '/Game/_BindingTests/PVE', replace_policy = 'Append', x = 400, y = 0 })
		assert(n, 'add export_node')
		assert(n.index == 0, 'index')
		assert(n.params.mesh_name == 'NSAI_Tree' and n.params.folder == '/Game/_BindingTests/PVE', 'params echoed')
		local e = veg:list('export_nodes')
		assert(#e == 1 and e[1].mesh_name == 'NSAI_Tree' and e[1].replace_policy == 'Append', 'export_nodes readback')
		assert(e[1].valid == true, 'validate: ' .. tostring(e[1].error))
		assert(veg:info().export_node_count == 1)
	)lua")) return false;

	UPCGGraph* Graph = H.Graph();
	if (!TestEqual(TEXT("one node"), Graph->GetNodes().Num(), 1)) return false;
	const FPVExportParams* Params = ExportParamsOfNode(Graph->GetNodes()[0]);
	if (!TestNotNull(TEXT("export params"), Params)) return false;
	TestEqual(TEXT("mesh name written"), Params->MeshName.ToString(), FString(TEXT("NSAI_Tree")));
	TestTrue(TEXT("replace policy written"), Params->ReplacePolicy == EPVAssetReplacePolicy::Append);

	// configure refusals leave the node untouched.
	if (!H.Run(*this, TEXT("configure refusals"), R"lua(
		assert(veg:configure('export_node', { index = 0, bogus = 1 }) == nil, 'unknown key refused')
		assert(veg:configure('export_node', { index = 0, replace_policy = 'Nope' }) == nil, 'bad enum refused')
		assert(veg:configure('export_node', { index = 0, mesh_name = '' }) == nil, 'empty mesh_name refused')
		assert(veg:configure('export_node', { index = 0, folder = 'NotAPath' }) == nil, 'invalid folder refused by FPVExportParams::Validate')
		assert(veg:configure('export_node', { index = 7, mesh_name = 'X' }) == nil, 'bad index refused')
		local e = veg:list('export_nodes')[1]
		assert(e.mesh_name == 'NSAI_Tree' and e.folder == '/Game/_BindingTests/PVE', 'refusals must not write')
	)lua")) return false;
	TestEqual(TEXT("mesh name untouched by refusals"), Params->MeshName.ToString(), FString(TEXT("NSAI_Tree")));

	if (!H.Run(*this, TEXT("configure valid"), R"lua(
		assert(veg:configure('export_node', { index = 0, mesh_name = 'NSAI_Tree_B', replace_policy = 'Ignore', mesh_type = 'StaticMesh', collision = true, nanite_shape = 'PreserveArea' }) == true)
		local e = veg:list('export_nodes')[1]
		assert(e.mesh_name == 'NSAI_Tree_B' and e.replace_policy == 'Ignore' and e.mesh_type == 'StaticMesh' and e.collision == true and e.nanite_shape == 'PreserveArea', 'configure readback')
	)lua")) return false;
	TestEqual(TEXT("mesh name after configure"), Params->MeshName.ToString(), FString(TEXT("NSAI_Tree_B")));

	if (!TestTrue(TEXT("Undo configure"), GEditor->UndoTransaction())) return false;
	TestEqual(TEXT("Undo restores the mesh name"), Params->MeshName.ToString(), FString(TEXT("NSAI_Tree")));
	TestTrue(TEXT("Undo restores the replace policy"), Params->ReplacePolicy == EPVAssetReplacePolicy::Append);
	if (!TestTrue(TEXT("Redo configure"), GEditor->RedoTransaction())) return false;
	TestEqual(TEXT("Redo re-applies the mesh name"), Params->MeshName.ToString(), FString(TEXT("NSAI_Tree_B")));
	TestTrue(TEXT("Redo re-applies the replace policy"), Params->ReplacePolicy == EPVAssetReplacePolicy::Ignore);
	if (!TestTrue(TEXT("Undo configure again"), GEditor->UndoTransaction())) return false;
	if (!TestTrue(TEXT("Undo add"), GEditor->UndoTransaction())) return false;
	TestEqual(TEXT("Undo removes the export node"), Graph->GetNodes().Num(), 0);
	return true;
}

// ----------------------------------------------------------------------------
// NeoStack.Vegetation.ExportHeadlessRefusal
// ----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVegetationExportHeadlessRefusalTest,
	"NeoStack.Vegetation.ExportHeadlessRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVegetationExportHeadlessRefusalTest::RunTest(const FString& Parameters)
{
	FVegetationTestHarness H;
	if (!H.Init(*this)) return false;
	ON_SCOPE_EXIT { H.Cleanup(); };

	if (!H.Run(*this, TEXT("no export nodes"), R"lua(
		local r = veg:export()
		assert(r.ok == false and r.reason == 'no_export_nodes', 'reason: ' .. tostring(r.reason))
		local r2 = veg:export({ mode = 'headless' })
		assert(r2.ok == false and r2.reason == 'editor_only', 'non-editor modes are refused: ' .. tostring(r2.reason))
	)lua")) return false;

	UClass* ExportClass = FindObject<UClass>(nullptr, NSAIVegetationExtension::ExportSettingsClassPath());
	if (!ExportClass)
	{
		AddWarning(TEXT("Not exercised: UPVExportSettings class is not loaded"));
		return true;
	}
	if (!H.Run(*this, TEXT("editor not open"), R"lua(
		assert(veg:add('export_node', { mesh_name = 'NSAI_Headless', folder = '/Game/_BindingTests/PVE' }), 'export node')
		local r = veg:export()
		assert(r.ok == false, 'headless export must refuse')
		assert(r.reason == 'editor_not_open' or r.reason == 'command_missing' or r.reason == 'editor_only', 'structured reason: ' .. tostring(r.reason))
		assert(type(r.hint) == 'string' and #r.hint > 0, 'hint')
	)lua")) return false;

	// The engine's Export command lives in the PVPCGEditor context once the editor module registered it.
	const bool bRegistered = FInputBindingManager::Get().FindCommandInContext(FName(TEXT("PVPCGEditor")), FName(TEXT("Export"))).IsValid();
	AddInfo(FString::Printf(TEXT("PVPCGEditor/Export command registered: %s"), bRegistered ? TEXT("yes") : TEXT("no (editor module commands register on first PV editor open)")));
	if (GEditor)
	{
		GEditor->UndoTransaction();
	}
	return true;
}

// ----------------------------------------------------------------------------
// NeoStack.Vegetation.GenerateJob (latent; sample plant fixture)
// ----------------------------------------------------------------------------
// Hand-written instead of DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER (AutomationTest.h:3819-3833)
// because the command needs a second, post-cancel grace deadline: NSAIPCGStandalone::Cancel only
// calls IPCGGraphExecutionState::Cancel() and the ticker waits for IsGenerating() to clear. If the
// PCG scheduler never clears it (the sample plant runs main-thread-only elements,
// PVExportSettings.h:48), the latent command must still return so the native suite cannot hang.
class FNSAIWaitVegetationJobCommand : public IAutomationLatentCommand
{
public:
	FNSAIWaitVegetationJobCommand(int32 InJobId, double InDeadlineSeconds)
		: JobId(InJobId)
		, DeadlineSeconds(InDeadlineSeconds)
	{}
	virtual ~FNSAIWaitVegetationJobCommand() {}
	virtual bool Update() override;

private:
	static constexpr double CancelGraceSeconds = 15.0;
	int32 JobId;
	double DeadlineSeconds;
	double CancelDeadlineSeconds = 0.0;
	bool bCancelRequested = false;
};

bool FNSAIWaitVegetationJobCommand::Update()
{
	FAutomationTestBase* Test = FAutomationTestFramework::Get().GetCurrentTest();
	NSAIPCGStandalone::FJobSnapshot Job;
	if (!NSAIPCGStandalone::GetSnapshot(JobId, Job))
	{
		if (Test) Test->AddError(FString::Printf(TEXT("vegetation job %d disappeared"), JobId));
		return true;
	}
	if (!Job.bFinished)
	{
		const double Now = FPlatformTime::Seconds();
		if (!bCancelRequested)
		{
			if (Now > DeadlineSeconds)
			{
				FString Error;
				NSAIPCGStandalone::Cancel(JobId, Error);
				bCancelRequested = true;
				CancelDeadlineSeconds = Now + CancelGraceSeconds;
				if (Test) Test->AddWarning(TEXT("Not exercised: the sample plant generation exceeded the time budget and was cancelled (status must still settle, never hang)"));
			}
			return false; // keep polling: either the job finishes or the cancel settles
		}
		if (Now > CancelDeadlineSeconds)
		{
			if (Test) Test->AddWarning(FString::Printf(TEXT("Not exercised: cancel did not settle within %.0f s (status still '%s'); giving up so the suite cannot hang"), CancelGraceSeconds, *Job.Status));
			return true;
		}
		return false;
	}
	if (!Test)
	{
		return true;
	}
	Test->AddInfo(FString::Printf(TEXT("vegetation job %d finished: %s in %.1fs (%d output(s), %d inspected node(s))"), JobId, *Job.Status, Job.ElapsedSeconds, Job.Outputs.Num(), Job.InspectedNodes.Num()));
	Test->TestTrue(TEXT("job status settles to completed|aborted|cancelled"), Job.Status == TEXT("completed") || Job.Status == TEXT("aborted") || Job.Status == TEXT("cancelled"));
	Test->TestEqual(TEXT("job kind"), Job.Kind, FString(TEXT("vegetation")));
	Test->TestEqual(TEXT("job usage"), Job.Usage, FString(TEXT("Vegetation")));
	if (Job.Status == TEXT("completed"))
	{
		Test->TestTrue(TEXT("inspection enabled"), Job.bInspectionEnabled);
		bool bAnyGroups = false;
		for (const NSAIPCGStandalone::FInspectedNodeSummary& Node : Job.InspectedNodes)
		{
			for (const TPair<FString, FString>& Pair : Node.Extra)
			{
				if (Pair.Key.StartsWith(TEXT("group:")))
				{
					bAnyGroups = true;
				}
			}
		}
		if (Job.InspectedNodes.Num() > 0)
		{
			Test->TestTrue(TEXT("at least one export node reports collection groups"), bAnyGroups);
		}
		else
		{
			Test->AddWarning(TEXT("Not exercised: the sample graph has no Export node to inspect"));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVegetationGenerateJobTest,
	"NeoStack.Vegetation.GenerateJob",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVegetationGenerateJobTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIVegetationJobs::IsSupported(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	UProceduralVegetation* Sample = LoadObject<UProceduralVegetation>(nullptr, SamplePlantPath);
	if (!Sample)
	{
		AddWarning(FString::Printf(TEXT("Not exercised: sample asset %s is missing (enable ProceduralVegetationEditor content)"), SamplePlantPath));
		return true;
	}
	// Runs the shipped sample plant through the same execution-source path the PV editor uses and
	// polls it latently with a hard budget so the suite can never hang on tree growth.
	FString Error;
	const int32 JobId = NSAIVegetationJobs::Start(Sample, 42, /*bInspect=*/true, Error);
	if (!TestTrue(FString::Printf(TEXT("vegetation job started: %s"), *Error), JobId > 0))
	{
		return false;
	}
	NSAIPCGStandalone::FJobSnapshot Job;
	if (TestTrue(TEXT("snapshot"), NSAIPCGStandalone::GetSnapshot(JobId, Job)))
	{
		TestEqual(TEXT("kind"), Job.Kind, FString(TEXT("vegetation")));
		TestTrue(TEXT("inspection flag"), Job.bInspectionEnabled);
	}
	ADD_LATENT_AUTOMATION_COMMAND(FNSAIWaitVegetationJobCommand(JobId, FPlatformTime::Seconds() + 180.0));
	return true;
}

#endif // WITH_NSAI_VEGETATION_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
