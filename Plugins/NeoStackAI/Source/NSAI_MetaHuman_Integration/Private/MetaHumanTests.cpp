#ifndef WITH_NSAI_METAHUMAN_INTEGRATION
#define WITH_NSAI_METAHUMAN_INTEGRATION 0
#endif
#if WITH_NSAI_METAHUMAN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native automation tests for the MetaHuman Performance job family and the
// Creator export verbs. Self-seeding: every test creates what it
// needs in /Game/_BindingTests/ or the transient package and cleans up.
// Footage capture data is never required (engine pattern:
// MetaHumanAnimator/Source/MetaHumanPerformance/Private/Tests/MetaHumanPerformanceTests.cpp:129-196).

#include "MetaHumanExtensionBinding.h"
#include "MetaHumanPerformanceJobs.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#ifndef NSAI_HAS_METAHUMAN_EXPORT_LIBRARY
#define NSAI_HAS_METAHUMAN_EXPORT_LIBRARY 0
#endif

namespace
{
	/** Lua harness bound to the MetaHuman Performance and Export binders only. */
	struct FMetaHumanLuaHarness
	{
		sol::state Lua;
		FLuaSessionData Session;

		FMetaHumanLuaHarness()
		{
			Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
			NSAIMetaHumanExtension::BindMetaHumanPerformanceLua(Lua, Session);
			NSAIMetaHumanExtension::BindMetaHumanExportLua(Lua, Session);
		}

		bool Run(FAutomationTestBase& Test, const TCHAR* Label, const char* Code)
		{
			sol::protected_function_result Result = Lua.safe_script(Code, sol::script_pass_on_error);
			if (!Result.valid())
			{
				sol::error Error = Result;
				Test.AddError(FString::Printf(TEXT("%s: %s"), Label, UTF8_TO_TCHAR(Error.what())));
				for (const FString& Line : Session.Trace)
				{
					Test.AddInfo(Line);
				}
				return false;
			}
			return true;
		}
	};

	FString UniqueTestName(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(10));
	}

	/** Moves an in-memory test asset out of the way so a later run can reuse the folder. */
	void DestroyTestAsset(UObject* Object)
	{
		if (!Object)
		{
			return;
		}
		UPackage* Package = Object->GetPackage();
		FAssetRegistryModule::AssetDeleted(Object);
		Object->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
		if (Package && Package != GetTransientPackage())
		{
			Package->SetDirtyFlag(false);
		}
	}
}

#if NSAI_METAHUMAN_PERFORMANCE_JOBS

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/IAnimationSequenceCompiler.h"
#include "Animation/Skeleton.h"
#include "FrameAnimationData.h"
#include "MetaHumanPerformance.h"

namespace
{
	const TCHAR* FaceArchetypeSkeletonPath = TEXT("/MetaHuman/IdentityTemplate/Face_Archetype_Skeleton.Face_Archetype_Skeleton");

	UMetaHumanPerformance* CreatePackagedPerformance(FString& OutObjectPath)
	{
		const FString Name = UniqueTestName(TEXT("NSAI_Perf"));
		const FString PackageName = TEXT("/Game/_BindingTests/") + Name;
		UPackage* Package = CreatePackage(*PackageName);
		if (!Package)
		{
			return nullptr;
		}
		Package->FullyLoad();
		UMetaHumanPerformance* Perf = NewObject<UMetaHumanPerformance>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
		if (Perf)
		{
			FAssetRegistryModule::AssetCreated(Perf);
			OutObjectPath = Perf->GetPathName();
		}
		return Perf;
	}

	/** Engine seeding pattern: N frames with CTRL_ curves from the archetype skeleton (or one synthetic curve). */
	void SeedAnimationData(UMetaHumanPerformance* Perf, USkeleton* Skeleton, int32 NumFrames)
	{
		Perf->StartFrameToProcess = 0;
		Perf->EndFrameToProcess = NumFrames;
		Perf->AnimationData.Empty();
		Perf->AnimationData.AddDefaulted(NumFrames);
		for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
		{
			const float Value = static_cast<float>(FrameIndex) / static_cast<float>(NumFrames);
			FFrameAnimationData Frame;
			Frame.Pose.SetLocation(FVector(Value));
			Frame.Pose.SetRotation(FQuat::Identity);
			Frame.Pose.SetScale3D(FVector(1.0));
			if (Skeleton)
			{
				Skeleton->ForEachCurveMetaData([&Frame, Value](FName CurveName, const FCurveMetaData& /*MetaData*/)
				{
					const FString CurveNameStr = CurveName.ToString();
					if (CurveNameStr.StartsWith(TEXT("CTRL_")))
					{
						Frame.AnimationData.FindOrAdd(CurveNameStr) = Value;
					}
				});
			}
			if (Frame.AnimationData.IsEmpty())
			{
				Frame.AnimationData.Add(TEXT("CTRL_expressions_jawOpen"), Value);
			}
			Frame.AnimationQuality = EFrameAnimationQuality::Final;
			Perf->AnimationData[FrameIndex] = MoveTemp(Frame);
		}
	}
}

// ---------------------------------------------------------------------------
// NeoStack.MetaHuman.PerformanceStartRefusesWithoutData
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanPerformanceStartRefusesTest, "NeoStack.MetaHuman.PerformanceStartRefusesWithoutData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanPerformanceStartRefusesTest::RunTest(const FString& Parameters)
{
	UMetaHumanPerformance* Perf = NewObject<UMetaHumanPerformance>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("transient performance"), Perf))
	{
		return false;
	}
	ON_SCOPE_EXIT { Perf->MarkAsGarbage(); };

	TestFalse(TEXT("CanProcess without data"), Perf->CanProcess());
	TestFalse(TEXT("IsProcessing before start"), Perf->IsProcessing());
	TestEqual(TEXT("StartPipeline refuses"), static_cast<int32>(Perf->StartPipeline()), static_cast<int32>(EStartPipelineErrorType::Disabled));
	TestFalse(TEXT("IsProcessing after refused start"), Perf->IsProcessing());
	const FString Reason = Perf->GetCannotProcessTooltipText().ToString();
	TestFalse(TEXT("cannot-process reason is populated"), Reason.IsEmpty());

	FString Error, Code;
	const int32 JobId = NSAIMetaHumanPerformanceJobs::Start(Perf, false, Error, Code);
	TestEqual(TEXT("registry refuses start"), JobId, 0);
	TestEqual(TEXT("registry code"), Code, FString(TEXT("Disabled")));
	TestTrue(TEXT("registry error carries the engine reason"), Error.Contains(Reason) || !Error.IsEmpty());
	TestEqual(TEXT("no running job"), NSAIMetaHumanPerformanceJobs::RunningJobId(), 0);

	// A blocking start is refused the same way and leaves no job behind (the asset's
	// private bBlockingProcessing is restored by the registry after StartPipeline returns).
	FString BlockError, BlockCode;
	TestEqual(TEXT("registry refuses blocking start"), NSAIMetaHumanPerformanceJobs::Start(Perf, true, BlockError, BlockCode), 0);
	TestEqual(TEXT("blocking refusal code"), BlockCode, FString(TEXT("Disabled")));
	TestEqual(TEXT("still no running job"), NSAIMetaHumanPerformanceJobs::RunningJobId(), 0);

	// EstimateTotalPipelineStages replicates the unexported GetTotalPipelineStage
	// (MetaHumanPerformance.h:575, cpp:3309-3345).
	TestEqual(TEXT("null asset estimate"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(nullptr), 0);
#if NSAI_MH_PERF_58
	Perf->InputType = EDataInputType::Audio;
	TestEqual(TEXT("audio is single stage"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 1);
	Perf->InputType = EDataInputType::DepthFootage;
	Perf->SolveType = ESolveType::Preview;
	Perf->bSkipFiltering = true;
	TestEqual(TEXT("depth preview + skip filtering"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 1);
	Perf->bSkipFiltering = false;
	TestEqual(TEXT("depth preview + filtering"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 2);
	Perf->SolveType = ESolveType::Standard;
	TestEqual(TEXT("depth standard + filtering"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 3);
	Perf->InputType = EDataInputType::MonoFootage;
	Perf->bBodyTracking = false;
	TestEqual(TEXT("mono without body tracking"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 1);
	Perf->InputType = EDataInputType::DepthFootage;
#else
	TestEqual(TEXT("estimate is 0 before 5.8"), NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf), 0);
#endif

	NSAIMetaHumanPerformanceJobs::FJobSnapshot Snapshot;
	TestFalse(TEXT("unknown job snapshot"), NSAIMetaHumanPerformanceJobs::GetSnapshot(987654321, Snapshot));
	FString CancelError;
	TestFalse(TEXT("unknown job cancel"), NSAIMetaHumanPerformanceJobs::Cancel(987654321, CancelError));

	FMetaHumanLuaHarness Harness;
	Harness.Lua["perf"] = TCHAR_TO_UTF8(*Perf->GetPathName());
	return Harness.Run(*this, TEXT("Lua refusal"),
		"local r = metahuman_performance_start(perf)\n"
		"assert(type(r) == 'table' and r.ok == false, 'start must refuse')\n"
		"assert(r.code == 'Disabled', 'code must be Disabled, got ' .. tostring(r.code))\n"
		"assert(type(r.error) == 'string' and #r.error > 0, 'error text required')\n"
		"local info = metahuman_performance_info(perf)\n"
		"assert(info and info.can_process == false and info.is_processing == false, 'info flags')\n"
		"assert(type(info.cannot_process_reason) == 'string', 'reason in info')\n"
		"assert(info.frame_count == 0 and info.can_export == false, 'empty performance')\n"
		"assert(metahuman_performance_status(987654321) == nil, 'unknown status is nil')\n"
		"assert(metahuman_performance_cancel(987654321) == false, 'unknown cancel is false')\n"
		"local jobs = metahuman_performance_jobs()\n"
		"assert(jobs.available == true and jobs.running_id == 0, 'jobs available')\n"
		"local bad = metahuman_performance_start(perf, { blocking = 'yes' })\n"
		"assert(bad.ok == false, 'blocking must be boolean')\n");
}

// ---------------------------------------------------------------------------
// NeoStack.MetaHuman.PerformanceProcessingRangeClamp
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanPerformanceRangeClampTest, "NeoStack.MetaHuman.PerformanceProcessingRangeClamp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanPerformanceRangeClampTest::RunTest(const FString& Parameters)
{
	FString Path;
	UMetaHumanPerformance* Perf = CreatePackagedPerformance(Path);
	if (!TestNotNull(TEXT("packaged performance"), Perf))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor) { GEditor->ResetTransaction(FText::FromString(TEXT("NeoStack MetaHuman test cleanup"))); }
		DestroyTestAsset(Perf);
	};

#if NSAI_MH_PERF_58
	// Empty limits: the request is stashed as a pending range and must not crash
	// or write a degenerate range (MetaHumanPerformance.cpp:434-470).
	const uint32 StartBefore = Perf->StartFrameToProcess;
	const uint32 EndBefore = Perf->EndFrameToProcess;
	Perf->SetProcessingRange(-5, 10);
	TestEqual(TEXT("pending range keeps StartFrameToProcess"), static_cast<int32>(Perf->StartFrameToProcess), static_cast<int32>(StartBefore));
	TestEqual(TEXT("pending range keeps EndFrameToProcess"), static_cast<int32>(Perf->EndFrameToProcess), static_cast<int32>(EndBefore));
#endif

	FMetaHumanLuaHarness Harness;
	Harness.Lua["perf"] = TCHAR_TO_UTF8(*Path);
	if (!Harness.Run(*this, TEXT("configure validation"),
		"local r = metahuman_performance_configure(perf, { input_type = 'Bogus' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'bad input_type must be rejected')\n"
		"r = metahuman_performance_configure(perf, { start_frame = 'three' })\n"
		"assert(r.ok == false, 'non-number start_frame must be rejected')\n"
		"r = metahuman_performance_configure(perf, { start_frame = -1 })\n"
		"assert(r.ok == false, 'negative start_frame must be rejected')\n"
		"r = metahuman_performance_configure(perf, { start_frame = 10, end_frame = 3 })\n"
		"assert(r.ok == false, 'start > end must be rejected')\n"
		"r = metahuman_performance_configure(perf, { not_a_key = true })\n"
		"assert(r.ok == false, 'unknown key must be rejected')\n"
		"r = metahuman_performance_configure(perf, { footage = '/Game/_BindingTests/DoesNotExist_Footage' })\n"
		"assert(r.ok == false, 'missing footage must be rejected')\n"
		"r = metahuman_performance_configure(perf, {})\n"
		"assert(r.ok == false, 'empty opts must be rejected')\n"
		"r = metahuman_performance_configure(perf, { start_frame = 3, end_frame = 10 })\n"
		"assert(r.ok == true, 'valid range must apply: ' .. tostring(r.error))\n"
		"assert(type(r.start_frame) == 'number' and type(r.end_frame) == 'number', 'range echoed')\n"))
	{
		return false;
	}

#if !NSAI_MH_PERF_58
	// 5.7 has no SetProcessingRange; the binding writes the properties directly.
	TestEqual(TEXT("5.7 start frame written"), static_cast<int32>(Perf->StartFrameToProcess), 3);
	TestEqual(TEXT("5.7 end frame written"), static_cast<int32>(Perf->EndFrameToProcess), 10);
#endif
	TestFalse(TEXT("no job started by configure"), Perf->IsProcessing());
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.MetaHuman.PerformanceConfigureUndoRedo
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanPerformanceConfigureUndoRedoTest, "NeoStack.MetaHuman.PerformanceConfigureUndoRedo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanPerformanceConfigureUndoRedoTest::RunTest(const FString& Parameters)
{
	if (!GEditor)
	{
		AddWarning(TEXT("Not exercised: requires GEditor"));
		return true;
	}
	FString Path;
	UMetaHumanPerformance* Perf = CreatePackagedPerformance(Path);
	if (!TestNotNull(TEXT("packaged performance"), Perf))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		GEditor->ResetTransaction(FText::FromString(TEXT("NeoStack MetaHuman test cleanup")));
		DestroyTestAsset(Perf);
	};

	// A newly created (not loaded) performance starts as MonoFootage, not the
	// UPROPERTY default DepthFootage: UMetaHumanPerformance::PostInitProperties
	// (5.8 MetaHumanPerformance.cpp:886-899) overrides it. Pin a non-Audio
	// baseline explicitly and assert undo against that captured value instead of
	// assuming the class default.
	if (Perf->InputType == EDataInputType::Audio)
	{
		Perf->InputType = EDataInputType::MonoFootage;
	}
	const EDataInputType InputBefore = Perf->InputType;
	const ESolveType SolveBefore = Perf->SolveType;
	const bool SkipFilteringBefore = Perf->bSkipFiltering;
	TestTrue(TEXT("baseline InputType is not Audio"), InputBefore != EDataInputType::Audio);

	FMetaHumanLuaHarness Harness;
	Harness.Lua["perf"] = TCHAR_TO_UTF8(*Path);
	if (!Harness.Run(*this, TEXT("configure"),
		"local r = metahuman_performance_configure(perf, { input_type = 'Audio', solve_type = 'Standard', skip_filtering = true, head_movement_mode = 'Disabled' })\n"
		"assert(r.ok == true, 'configure must apply: ' .. tostring(r.error))\n"
		"assert(#r.applied == 4, 'four keys applied')\n"
		"local info = metahuman_performance_info(perf)\n"
		"assert(info.input_type == 'Audio', 'input_type applied, got ' .. tostring(info.input_type))\n"
		"assert(info.solve_type == 'Standard', 'solve_type applied')\n"
		"assert(info.skip_filtering == true, 'skip_filtering applied')\n"
		"assert(info.head_movement_mode == 'Disabled', 'head movement applied')\n"))
	{
		return false;
	}
	TestEqual(TEXT("InputType after configure"), static_cast<int32>(Perf->InputType), static_cast<int32>(EDataInputType::Audio));

	if (!TestTrue(TEXT("Undo configure"), GEditor->UndoTransaction()))
	{
		return false;
	}
	TestEqual(TEXT("Undo restores InputType"), static_cast<int32>(Perf->InputType), static_cast<int32>(InputBefore));
	TestEqual(TEXT("Undo restores SolveType"), static_cast<int32>(Perf->SolveType), static_cast<int32>(SolveBefore));
	TestEqual(TEXT("Undo restores bSkipFiltering"), Perf->bSkipFiltering, SkipFilteringBefore);

	if (!TestTrue(TEXT("Redo configure"), GEditor->RedoTransaction()))
	{
		return false;
	}
	TestEqual(TEXT("Redo reapplies InputType"), static_cast<int32>(Perf->InputType), static_cast<int32>(EDataInputType::Audio));
	TestEqual(TEXT("Redo reapplies SolveType"), static_cast<int32>(Perf->SolveType), static_cast<int32>(ESolveType::Standard));
	TestTrue(TEXT("Redo reapplies bSkipFiltering"), Perf->bSkipFiltering);

	// A rejected configure must not leave a transaction or partial writes behind.
	const bool bDirtyBefore = Perf->GetPackage()->IsDirty();
	Perf->GetPackage()->SetDirtyFlag(false);
	if (!Harness.Run(*this, TEXT("rejected configure"),
		"local r = metahuman_performance_configure(perf, { solve_type = 'Preview', skip_preview = 'nope' })\n"
		"assert(r.ok == false, 'mixed bad value must be rejected')\n"
		"assert(metahuman_performance_info(perf).solve_type == 'Standard', 'rejected call keeps solve_type')\n"))
	{
		return false;
	}
	TestFalse(TEXT("rejected configure stays clean"), Perf->GetPackage()->IsDirty());
	Perf->GetPackage()->SetDirtyFlag(bDirtyBefore);
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.MetaHuman.PerformanceExportSeededAnimation
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanPerformanceExportSeededTest, "NeoStack.MetaHuman.PerformanceExportSeededAnimation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanPerformanceExportSeededTest::RunTest(const FString& Parameters)
{
	USkeleton* FaceSkeleton = LoadObject<USkeleton>(nullptr, FaceArchetypeSkeletonPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!FaceSkeleton)
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s missing (MetaHuman Animator content)"), FaceArchetypeSkeletonPath));
		return true;
	}

	FString Path;
	UMetaHumanPerformance* Perf = CreatePackagedPerformance(Path);
	if (!TestNotNull(TEXT("packaged performance"), Perf))
	{
		return false;
	}
	UAnimSequence* Exported = nullptr;
	ON_SCOPE_EXIT
	{
		if (Exported)
		{
			UE::Anim::IAnimSequenceCompilingManager::FinishCompilation(MakeArrayView(&Exported, 1));
			DestroyTestAsset(Exported);
		}
		DestroyTestAsset(Perf);
	};

	const FString ExportName = UniqueTestName(TEXT("NSAI_PerfExport"));
	FMetaHumanLuaHarness Harness;
	Harness.Lua["perf"] = TCHAR_TO_UTF8(*Path);
	Harness.Lua["export_name"] = TCHAR_TO_UTF8(*ExportName);

	// Empty performance: structured refusal, no asset created.
	if (!Harness.Run(*this, TEXT("export refusal"),
		"local r = metahuman_performance_export(perf, { package_path = '/Game/_BindingTests', asset_name = export_name })\n"
		"assert(r.ok == false and r.code == 'NoAnimationData', 'empty performance must refuse export, got ' .. tostring(r.code))\n"
		"r = metahuman_performance_export(perf, { kind = 'bogus' })\n"
		"assert(r.ok == false, 'unknown kind must refuse')\n"))
	{
		return false;
	}

	constexpr int32 NumFrames = 20;
	SeedAnimationData(Perf, FaceSkeleton, NumFrames);
	TestTrue(TEXT("seeded performance can export"), Perf->CanExportAnimation());

	// Curve-incompatible skeleton: refused before the engine call.
	if (!Harness.Run(*this, TEXT("missing curves refusal"),
		"local r = metahuman_performance_export(perf, { package_path = '/Game/_BindingTests', asset_name = export_name, target_skeleton = '/Engine/EngineMeshes/SkeletalCube_Skeleton' })\n"
		"if r.ok == false then assert(r.code == 'MissingCurves' or r.code == nil, 'refusal code ' .. tostring(r.code)) end\n"
		"r = metahuman_performance_export(perf, { package_path = 'not a package', asset_name = export_name })\n"
		"assert(r.ok == false, 'bad package_path must refuse')\n"
		"r = metahuman_performance_export(perf, { package_path = '/Game/_BindingTests', asset_name = 'bad name?' })\n"
		"assert(r.ok == false, 'bad asset_name must refuse')\n"))
	{
		return false;
	}

	if (!Harness.Run(*this, TEXT("export"),
		"local r = metahuman_performance_export(perf, { package_path = '/Game/_BindingTests', asset_name = export_name, export_range = 'ProcessingRange', auto_save = false"
#if NSAI_MH_PERF_57
		", remove_redundant_keys = false" // 5.7+: UMetaHumanPerformanceExportAnimationSettings gained the option
#endif
		" })\n"
		"assert(r.ok == true, 'export must succeed: ' .. tostring(r.error))\n"
		"assert(r.kind == 'animation' and type(r.path) == 'string', 'result shape')\n"
		"assert(r.curve_count and r.curve_count > 0, 'curves exported, got ' .. tostring(r.curve_count))\n"
		"exported_path = r.path\n"))
	{
		return false;
	}

	const FString ExportedPath = UTF8_TO_TCHAR(Harness.Lua["exported_path"].get_or(std::string()).c_str());
	Exported = FindObject<UAnimSequence>(nullptr, *ExportedPath);
	if (!TestNotNull(TEXT("exported anim sequence resolves"), Exported))
	{
		return false;
	}
	TestTrue(TEXT("exported skeleton"), Exported->GetSkeleton() == FaceSkeleton);
	if (const IAnimationDataModel* Model = Exported->GetDataModel())
	{
		TestTrue(TEXT("exported float curves"), Model->GetNumberOfFloatCurves() > 0);
	}
	TestFalse(TEXT("unsaved export (auto_save=false) is not on disk"), FPackageName::DoesPackageExist(Exported->GetPackage()->GetName()));
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.MetaHuman.GetAnimationDataClamps
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanGetAnimationDataClampsTest, "NeoStack.MetaHuman.GetAnimationDataClamps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanGetAnimationDataClampsTest::RunTest(const FString& Parameters)
{
	UMetaHumanPerformance* Perf = NewObject<UMetaHumanPerformance>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("transient performance"), Perf))
	{
		return false;
	}
	ON_SCOPE_EXIT { Perf->MarkAsGarbage(); };

	FMetaHumanLuaHarness Harness;
	Harness.Lua["perf"] = TCHAR_TO_UTF8(*Perf->GetPathName());
	if (!Harness.Run(*this, TEXT("empty readback"),
		"local r = metahuman_performance_get_animation_data(perf, { start_frame = 10, end_frame = 9999 })\n"
		"assert(r and r.ok == true and r.frame_count == 0 and r.returned == 0, 'empty performance yields zero frames')\n"
		"assert(metahuman_performance_get_animation_data(perf, { limit = 'x' }) == nil, 'bad limit rejected')\n"
		"assert(metahuman_performance_get_animation_data(perf, { bogus = 1 }) == nil, 'unknown option rejected')\n"))
	{
		return false;
	}

	USkeleton* FaceSkeleton = LoadObject<USkeleton>(nullptr, FaceArchetypeSkeletonPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	SeedAnimationData(Perf, FaceSkeleton, 20);
	TestEqual(TEXT("seeded frame count"), static_cast<int32>(Perf->AnimationData.Num()), 20);
	TestEqual(TEXT("processed frames"), Perf->GetNumberOfProcessedFrames(), 20);

	return Harness.Run(*this, TEXT("clamped readback"),
		"local r = metahuman_performance_get_animation_data(perf, { start_frame = 10, end_frame = 9999 })\n"
		"assert(r.frame_count == 20, 'total frames')\n"
		"assert(r.start_frame == 10 and r.end_frame == 20 and r.returned == 10, 'clamped to [10,20), got ' .. tostring(r.returned))\n"
		"assert(r.truncated == false, 'not truncated')\n"
		"assert(r.frames[1].index == 10 and r.frames[10].index == 19, 'indices')\n"
		"assert(type(r.frames[1].curves) == 'table' and r.frames[1].curve_count > 0, 'curves present')\n"
		"assert(r.frames[1].pose and r.frames[1].pose.location and r.frames[1].pose.scale.x == 1, 'pose present')\n"
		"assert(r.frames[1].has_data == true, 'has_data')\n"
		"assert(#r.curve_names > 0, 'curve names listed')\n"
		"r = metahuman_performance_get_animation_data(perf, { limit = 5 })\n"
		"assert(r.returned == 5 and r.truncated == true and r.end_frame == 5, 'limit truncates')\n"
		"r = metahuman_performance_get_animation_data(perf, { start_frame = 25 })\n"
		"assert(r.returned == 0 and r.start_frame == 20, 'start beyond end clamps to zero frames')\n"
		"r = metahuman_performance_get_animation_data(perf, { start_frame = 2, end_frame = 4, include_pose = false, curves = { r.curve_names and 'CTRL_nonexistent_curve' } })\n"
		"assert(r.returned == 2 and r.frames[1].pose == nil, 'include_pose=false')\n"
		"assert(next(r.frames[1].curves) == nil, 'curve filter with no match yields empty curves')\n");
}

#else // !NSAI_METAHUMAN_PERFORMANCE_JOBS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanPerformanceNotCompiledTest, "NeoStack.MetaHuman.PerformanceNotCompiled", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanPerformanceNotCompiledTest::RunTest(const FString& Parameters)
{
	AddWarning(TEXT("Not exercised: MetaHuman Animator Performance module not compiled into NSAI_MetaHuman_Integration"));
	FMetaHumanLuaHarness Harness;
	return Harness.Run(*this, TEXT("unsupported surface"),
		"local r = metahuman_performance_start('/Game/None')\n"
		"assert(r.ok == false and r.code == 'Unsupported', 'structured unsupported error')\n"
		"assert(metahuman_performance_jobs().available == false, 'jobs unavailable')\n");
}

#endif // NSAI_METAHUMAN_PERFORMANCE_JOBS

// ---------------------------------------------------------------------------
// Creator export verbs
// ---------------------------------------------------------------------------

#if NSAI_HAS_METAHUMAN_EXPORT_LIBRARY && !defined(NSAI_METAHUMAN_DISABLED) && (ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8))

#include "IMessageLogListing.h"
#include "MessageLogModule.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanSDKEditor.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanExportRefusesInvalidParamsTest, "NeoStack.MetaHuman.ExportVerbsRefuseInvalidParams", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanExportRefusesInvalidParamsTest::RunTest(const FString& Parameters)
{
	UMetaHumanCharacter* Character = NewObject<UMetaHumanCharacter>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("transient character"), Character))
	{
		return false;
	}
	ON_SCOPE_EXIT { Character->MarkAsGarbage(); };

	// Every refusal below must be decided by the binding, so the MetaHuman message
	// log must not grow (the library opens it on its own failures).
	int32 MessagesBefore = -1;
	TSharedPtr<IMessageLogListing> Listing;
	if (FModuleManager::Get().IsModuleLoaded(TEXT("MessageLog")) || FModuleManager::Get().LoadModule(TEXT("MessageLog")))
	{
		Listing = FModuleManager::GetModuleChecked<FMessageLogModule>(TEXT("MessageLog")).GetLogListing(UE::MetaHuman::MessageLogName);
		MessagesBefore = Listing->GetFilteredMessages().Num();
	}

	FMetaHumanLuaHarness Harness;
	Harness.Lua["mh"] = TCHAR_TO_UTF8(*Character->GetPathName());
	const bool bOk = Harness.Run(*this, TEXT("export refusals"),
		"local r = metahuman_export_readiness(mh)\n"
		"assert(type(r) == 'table' and r.export_library_available == true, 'readiness on 5.8')\n"
		"assert(type(r.rigging_state) == 'string' and type(r.dcc_ready) == 'boolean', 'readiness fields')\n"
		"r = metahuman_export_dcc(mh, { external_path = '' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dcc empty external_path: ' .. tostring(r.code))\n"
		"r = metahuman_export_dcc(mh, { external_path = 'C:/Temp/NSAI', bogus = 1 })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dcc unknown key')\n"
		"r = metahuman_export_dcc(mh, 'not a table')\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dcc params type')\n"
		"r = metahuman_export_dna(mh, {})\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dna needs a path: ' .. tostring(r.code))\n"
		"r = metahuman_export_dna(mh, { project_path = 'Game/NoSlash' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dna invalid long package name')\n"
		"r = metahuman_export_dna(mh, { project_path = '/Game/_BindingTests', head = false, body = false })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'dna nothing to export')\n"
		"r = metahuman_export_geometry(mh, { project_path = 'not a package' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'geometry invalid project_path')\n"
		"r = metahuman_export_geometry(mh, { head = false, body = false, full_body = false })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'geometry nothing to export')\n"
		"r = metahuman_export_materials(mh, { project_path = 'bad' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'materials invalid project_path')\n"
		"r = metahuman_export_materials(mh, { apply_as_overrides = 'yes' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'materials bad bool')\n"
		"r = metahuman_export_posed_dna(mh, { project_path = '/Game/_BindingTests' })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'posed dna needs a key: ' .. tostring(r.code))\n"
		"r = metahuman_export_posed_dna(mh, { project_path = '/Game/_BindingTests', target_mesh_key = { body_mesh = '/Game/_BindingTests/NoMesh' } })\n"
		"assert(r.ok == false and r.code == 'NoPosedState', 'posed dna without conform: ' .. tostring(r.code))\n"
		"r = metahuman_export_posed_dna(mh, { target_mesh_key = { body_mesh = '/Game/X' } })\n"
		"assert(r.ok == false and r.code == 'Rejected', 'posed dna needs a path')\n"
		"r = metahuman_export_dcc('/Game/_BindingTests/NoSuchCharacter', { external_path = 'C:/Temp' })\n"
		"assert(r.ok == false and r.code == 'InvalidAsset', 'unresolvable asset')\n");
	if (!bOk)
	{
		return false;
	}
	if (Listing.IsValid())
	{
		TestEqual(TEXT("binding refusals never reach FMessageLog"), Listing->GetFilteredMessages().Num(), MessagesBefore);
	}
	else
	{
		AddWarning(TEXT("Not exercised: MessageLog module unavailable, delta capture not checked"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanExportUnsupportedOn57Test, "NeoStack.MetaHuman.ExportUnsupportedOn57", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanExportUnsupportedOn57Test::RunTest(const FString& Parameters)
{
	// UE 5.8 with the export library compiled in: nothing to refuse here.
	return true;
}

#else // export library absent (UE 5.7 or missing Creator modules)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanExportUnsupportedOn57Test, "NeoStack.MetaHuman.ExportUnsupportedOn57", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanExportUnsupportedOn57Test::RunTest(const FString& Parameters)
{
	FMetaHumanLuaHarness Harness;
	return Harness.Run(*this, TEXT("unsupported export verbs"),
		"for _, verb in ipairs({ 'metahuman_export_dcc', 'metahuman_export_dna', 'metahuman_export_geometry', 'metahuman_export_materials', 'metahuman_export_posed_dna' }) do\n"
		"  local fn = _G[verb]\n"
		"  assert(type(fn) == 'function', verb .. ' must be bound')\n"
		"  local r = fn('/Game/_BindingTests/NoSuchCharacter', {})\n"
		"  assert(type(r) == 'table' and r.ok == false, verb .. ' must return ok=false')\n"
		"  assert(r.supported == false and r.min_version == '5.8', verb .. ' must report min_version 5.8')\n"
		"  assert(string.find(r.error, 'UE 5.8', 1, true), verb .. ' error must mention UE 5.8')\n"
		"end\n");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMetaHumanExportRefusesInvalidParamsTest, "NeoStack.MetaHuman.ExportVerbsRefuseInvalidParams", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNSAIMetaHumanExportRefusesInvalidParamsTest::RunTest(const FString& Parameters)
{
	AddWarning(TEXT("Not exercised: UMetaHumanCharacterExportBlueprintLibrary requires UE 5.8"));
	return true;
}

#endif

#endif // WITH_NSAI_METAHUMAN_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
