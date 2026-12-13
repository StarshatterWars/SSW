// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack.Mutable.* automation tests. Self-seeding: every test creates its
// own Customizable Object through UCustomizableObjectFactory (base object node
// only, so compile outcomes are asserted as "callback fired" rather than
// "compiled"). Anything that needs a compiled model looks for a compiled
// UCustomizableObject under /Game and warns "Not exercised" when none exists.

#ifndef WITH_NSAI_MUTABLE_INTEGRATION
#define WITH_NSAI_MUTABLE_INTEGRATION 0
#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Factories/Factory.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCO/ICustomizableObjectEditorModule.h"
#include "MutableExtensionBinding.h"
#include "MutableJobs.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include <sol/sol.hpp>

#define LOCTEXT_NAMESPACE "NSAIMutableTests"

namespace
{
	using NSAIMutableJobs::FJobSnapshot;

	FString UniqueSuffix()
	{
		return FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12);
	}

	/** Creates a Customizable Object exactly like create_asset does: through UCustomizableObjectFactory (base object node). */
	UCustomizableObject* CreateFactoryObject(FAutomationTestBase& Test, const FString& PackagePath, const FString& AssetName, EObjectFlags Flags)
	{
		// Loading the editor module registers the factory class (the header is MinimalAPI, so resolve it by path).
		ICustomizableObjectEditorModule::Get();
		UClass* FactoryClass = FindObject<UClass>(nullptr, TEXT("/Script/CustomizableObjectEditor.CustomizableObjectFactory"));
		if (!Test.TestNotNull(TEXT("UCustomizableObjectFactory class"), FactoryClass))
		{
			return nullptr;
		}
		UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), FactoryClass);
		if (!Test.TestNotNull(TEXT("factory instance"), Factory))
		{
			return nullptr;
		}
		UPackage* Package = CreatePackage(*PackagePath);
		if (!Test.TestNotNull(TEXT("fixture package"), Package))
		{
			return nullptr;
		}
		UObject* Created = Factory->FactoryCreateNew(UCustomizableObject::StaticClass(), Package, FName(*AssetName), Flags, nullptr, GWarn);
		UCustomizableObject* Object = Cast<UCustomizableObject>(Created);
		Test.TestNotNull(TEXT("factory produced a UCustomizableObject"), Object);
		return Object;
	}

	/** Pumps the Mutable compiler (the editor module is an FTickableEditorObject; tests drive it directly) until the job finishes. */
	bool DriveJob(int32 JobId, double MaxSeconds)
	{
		const double Deadline = FPlatformTime::Seconds() + MaxSeconds;
		while (!NSAIMutableJobs::IsFinished(JobId) && FPlatformTime::Seconds() < Deadline)
		{
			if (ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get())
			{
				Module->Tick(/*bBlocking*/ true);
			}
			FPlatformProcess::Sleep(0.01f);
		}
		return NSAIMutableJobs::IsFinished(JobId);
	}

	bool IsTerminal(const FString& Status)
	{
		return Status == TEXT("completed") || Status == TEXT("failed") || Status == TEXT("skipped") || Status == TEXT("cancelled");
	}

	/** First compiled Customizable Object under /Game that is not one of our probes; null when the project has no sample. */
	UCustomizableObject* FindCompiledSampleObject()
	{
		IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
		TArray<FAssetData> Assets;
		Registry.GetAssetsByClass(UCustomizableObject::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses*/ true);
		for (const FAssetData& Asset : Assets)
		{
			const FString PackageName = Asset.PackageName.ToString();
			if (!PackageName.StartsWith(TEXT("/Game/")) || PackageName.StartsWith(TEXT("/Game/_BindingTests")))
			{
				continue;
			}
			if (UCustomizableObject* Object = Cast<UCustomizableObject>(Asset.GetAsset()))
			{
				if (Object->IsCompiled() && Object->GetParameterCount() > 0)
				{
					return Object;
				}
			}
		}
		return nullptr;
	}

	/** Unpins a /Temp probe so GC can collect it; a probe still referenced by a compile request only loses its dirty flag. */
	void ReleaseProbe(TStrongObjectPtr<UCustomizableObject>& Keep)
	{
		if (UCustomizableObject* Object = Keep.Get())
		{
			if (UPackage* Package = Object->GetPackage())
			{
				Package->SetDirtyFlag(false);
			}
			ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get();
			if (!Module || !Module->IsCompiling(*Object))
			{
				Object->ClearFlags(RF_Standalone | RF_Public);
				Object->MarkAsGarbage();
			}
		}
		Keep.Reset();
	}
}

// ---------------------------------------------------------------------------
// NeoStack.Mutable.CreateAndCompileFactoryObject
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableCreateAndCompileTest, "NeoStack.Mutable.CreateAndCompileFactoryObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutableCreateAndCompileTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIMutableJobs::IsAvailable(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	const FString Suffix = UniqueSuffix();
	UCustomizableObject* Object = CreateFactoryObject(*this, FString::Printf(TEXT("/Temp/NSAIMutable_Create_%s"), *Suffix),
		FString::Printf(TEXT("CO_Create_%s"), *Suffix), RF_Public | RF_Standalone | RF_Transactional);
	if (!Object)
	{
		return false;
	}
	TStrongObjectPtr<UCustomizableObject> Keep(Object);
	ON_SCOPE_EXIT { ReleaseProbe(Keep); };

	TestFalse(TEXT("factory-fresh object is not compiled"), Object->IsCompiled());
	TestEqual(TEXT("factory-fresh object exposes no parameters"), Object->GetParameterCount(), 0);
	TestEqual(TEXT("factory-fresh object exposes no states"), Object->GetStateCount(), 0);

	NSAIMutableJobs::FCompileOptions Options;
	Options.bAsync = false;
	Options.bSilent = true;
	Options.bSkipIfNotOutOfDate = false;
	FString Error;
	const int32 JobId = NSAIMutableJobs::StartCompile(Object, Options, Error);
	if (!TestTrue(FString::Printf(TEXT("synchronous compile job started (%s)"), *Error), JobId > 0))
	{
		return false;
	}
	TestTrue(TEXT("compile callback fired within 60 s"), DriveJob(JobId, 60.0));

	FJobSnapshot Job;
	TestTrue(TEXT("job snapshot exists"), NSAIMutableJobs::GetSnapshot(JobId, Job));
	TestTrue(TEXT("job finished"), Job.bFinished);
	TestTrue(FString::Printf(TEXT("terminal status (%s)"), *Job.Status), IsTerminal(Job.Status));
	TestTrue(TEXT("snapshot compiled flag mirrors IsCompiled()"), Job.bCompiled == Object->IsCompiled());
	TestTrue(TEXT("kind is compile"), Job.Kind == TEXT("compile"));
	TestTrue(TEXT("target is the object path"), Job.Target == Object->GetPathName());
	// Outcome of compiling a base-node-only graph is engine-defined; record it instead of asserting it.
	AddInfo(FString::Printf(TEXT("base-node-only compile -> status=%s compiled=%d errors=%d warnings=%d skipped=%d request_failed=%d error='%s'"),
		*Job.Status, Job.bCompiled, Job.bErrors, Job.bWarnings, Job.bSkipped, Job.bRequestFailed, *Job.Error));
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.Mutable.CompileJobLifecycle
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableCompileJobLifecycleTest, "NeoStack.Mutable.CompileJobLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutableCompileJobLifecycleTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIMutableJobs::IsAvailable(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	const FString Suffix = UniqueSuffix();
	UCustomizableObject* Object = CreateFactoryObject(*this, FString::Printf(TEXT("/Temp/NSAIMutable_Lifecycle_%s"), *Suffix),
		FString::Printf(TEXT("CO_Lifecycle_%s"), *Suffix), RF_Public | RF_Standalone | RF_Transactional);
	if (!Object)
	{
		return false;
	}
	TStrongObjectPtr<UCustomizableObject> Keep(Object);
	ON_SCOPE_EXIT { ReleaseProbe(Keep); };

	// Unknown ids.
	FString Error;
	TestFalse(TEXT("cancel of an unknown id is refused"), NSAIMutableJobs::Cancel(987654321, false, Error));
	TestTrue(TEXT("unknown id error names the id"), Error.Contains(TEXT("987654321")));
	FJobSnapshot Missing;
	TestFalse(TEXT("snapshot of an unknown id is refused"), NSAIMutableJobs::GetSnapshot(987654321, Missing));

	// Async job: running -> terminal.
	NSAIMutableJobs::FCompileOptions Options;
	Options.bAsync = true;
	Options.bSilent = true;
	Options.bSkipIfNotOutOfDate = false;
	const int32 JobId = NSAIMutableJobs::StartCompile(Object, Options, Error);
	if (!TestTrue(FString::Printf(TEXT("async compile job started (%s)"), *Error), JobId > 0))
	{
		return false;
	}
	FJobSnapshot Started;
	NSAIMutableJobs::GetSnapshot(JobId, Started);
	TestTrue(TEXT("fresh job is running or already terminal"), Started.Status == TEXT("running") || IsTerminal(Started.Status));
	TestTrue(TEXT("elapsed is non-negative"), Started.ElapsedSeconds >= 0.0);

	// A second request for the same object while the first is queued is refused (no duplicate requests).
	if (!Started.bFinished)
	{
		FString DuplicateError;
		TestEqual(TEXT("duplicate compile request refused while queued"), NSAIMutableJobs::StartCompile(Object, Options, DuplicateError), 0);
		TestTrue(TEXT("duplicate refusal explains the queue"), DuplicateError.Contains(TEXT("queued")));
	}

	TestTrue(TEXT("async job reached a terminal state within 60 s"), DriveJob(JobId, 60.0));
	FJobSnapshot Finished;
	NSAIMutableJobs::GetSnapshot(JobId, Finished);
	TestTrue(FString::Printf(TEXT("terminal status (%s)"), *Finished.Status), IsTerminal(Finished.Status));
	TestTrue(TEXT("finished job is listed"), NSAIMutableJobs::List().ContainsByPredicate([JobId](const FJobSnapshot& S) { return S.Id == JobId; }));
	TestFalse(TEXT("cancel of a finished job is refused"), NSAIMutableJobs::Cancel(JobId, false, Error));

	// Cancel path: queue a second job and cancel it. The engine cancels every pending request.
	ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get();
	if (!TestNotNull(TEXT("editor module"), Module))
	{
		return false;
	}
	const int32 CancelJobId = NSAIMutableJobs::StartCompile(Object, Options, Error);
	if (!TestTrue(FString::Printf(TEXT("second async compile job started (%s)"), *Error), CancelJobId > 0))
	{
		return false;
	}
	if (NSAIMutableJobs::IsFinished(CancelJobId))
	{
		AddWarning(TEXT("Not exercised: the second compile finished before Cancel could run (synchronous engine path)"));
		return true;
	}
	const bool bCancelled = NSAIMutableJobs::Cancel(CancelJobId, /*bForce*/ Module->GetNumCompileRequests() > 1, Error);
	TestTrue(FString::Printf(TEXT("cancel accepted (%s)"), *Error), bCancelled);
	FJobSnapshot Cancelled;
	NSAIMutableJobs::GetSnapshot(CancelJobId, Cancelled);
	TestTrue(TEXT("cancelled job is finished"), Cancelled.bFinished);
	TestTrue(FString::Printf(TEXT("cancelled status (%s)"), *Cancelled.Status), Cancelled.Status == TEXT("cancelled"));
	TestTrue(TEXT("cancel flag recorded"), Cancelled.bCancelRequested);
	TestEqual(TEXT("no compile requests remain queued"), Module->GetNumCompileRequests(), 0);
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.Mutable.InstanceParameterRefusals
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableInstanceParameterRefusalsTest, "NeoStack.Mutable.InstanceParameterRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutableInstanceParameterRefusalsTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIMutableJobs::IsAvailable(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	const FString Suffix = UniqueSuffix();
	UCustomizableObject* Object = CreateFactoryObject(*this, FString::Printf(TEXT("/Temp/NSAIMutable_Refusals_%s"), *Suffix),
		FString::Printf(TEXT("CO_Refusals_%s"), *Suffix), RF_Public | RF_Standalone | RF_Transactional);
	if (!Object)
	{
		return false;
	}
	TStrongObjectPtr<UCustomizableObject> KeepObject(Object);
	UCustomizableObjectInstance* Instance = Object->CreateInstance();
	if (!TestNotNull(TEXT("CreateInstance"), Instance))
	{
		ReleaseProbe(KeepObject);
		return false;
	}
	TStrongObjectPtr<UCustomizableObjectInstance> KeepInstance(Instance);
	TestTrue(TEXT("CreateInstance returns a transient instance"), Instance->HasAnyFlags(RF_Transient));
	TestTrue(TEXT("instance points back at the object"), Instance->GetCustomizableObject() == Object);

	sol::state Lua;
	FString Error;
	NSAIMutableParams::FStagedParameter Staged;

	// Every write is refused with a structured error while the object is uncompiled (the engine's setters would early-out silently).
	TestFalse(TEXT("unknown parameter refused"), NSAIMutableParams::Stage(Instance, TEXT("DoesNotExist"), sol::make_object(Lua, true), -1, Staged, Error));
	TestTrue(TEXT("refusal names the compile state"), Error.Contains(TEXT("not compiled")));
	Error.Reset();
	TestFalse(TEXT("wrong Lua type refused"), NSAIMutableParams::Stage(Instance, TEXT("Anything"), sol::make_object(Lua, 42.0), -1, Staged, Error));
	TestFalse(TEXT("refusal carries an error"), Error.IsEmpty());
	Error.Reset();
	TestFalse(TEXT("empty name refused"), NSAIMutableParams::Stage(Instance, TEXT(""), sol::make_object(Lua, true), -1, Staged, Error));
	Error.Reset();
	TestFalse(TEXT("bad range index refused"), NSAIMutableParams::Stage(Instance, TEXT("Anything"), sol::make_object(Lua, true), -5, Staged, Error));
	Error.Reset();
	sol::object ReadValue = NSAIMutableParams::Read(Lua, Instance, TEXT("DoesNotExist"), -1, Error);
	TestTrue(TEXT("read of an unknown parameter returns nil"), ReadValue.is<sol::lua_nil_t>());
	TestFalse(TEXT("read refusal carries an error"), Error.IsEmpty());
	TestTrue(TEXT("type lookup on uncompiled object is empty"), NSAIMutableParams::ParameterTypeName(Object, TEXT("DoesNotExist")).IsEmpty());
	TestEqual(TEXT("value range on uncompiled object is -1"), NSAIMutableParams::ValueRange(Instance, TEXT("DoesNotExist"), TEXT("Int")), -1);

	// Instance without an object.
	UCustomizableObjectInstance* Orphan = NewObject<UCustomizableObjectInstance>();
	TStrongObjectPtr<UCustomizableObjectInstance> KeepOrphan(Orphan);
	Error.Reset();
	TestFalse(TEXT("instance without object refused"), NSAIMutableParams::Stage(Orphan, TEXT("X"), sol::make_object(Lua, true), -1, Staged, Error));
	TestTrue(TEXT("orphan refusal names the missing object"), Error.Contains(TEXT("no Customizable Object")));
	Error.Reset();
	TestEqual(TEXT("update of an orphan refused"), NSAIMutableJobs::StartUpdate(Orphan, true, false, Error), 0);
	KeepOrphan.Reset();

	// Update on an uncompiled object is refused up front...
	Error.Reset();
	TestEqual(TEXT("update on uncompiled object refused"), NSAIMutableJobs::StartUpdate(Instance, true, /*bAllowUncompiled*/ false, Error), 0);
	TestTrue(TEXT("update refusal names the compile state"), Error.Contains(TEXT("not compiled")));

	// ...and, when explicitly allowed, ends as a failed job with an Error* result (ErrorUncompiled unless auto-compile kicked in).
	Error.Reset();
	const int32 UpdateJobId = NSAIMutableJobs::StartUpdate(Instance, true, /*bAllowUncompiled*/ true, Error);
	if (!TestTrue(FString::Printf(TEXT("allow_auto_compile update started (%s)"), *Error), UpdateJobId > 0))
	{
		ReleaseProbe(KeepObject);
		return false;
	}
	FJobSnapshot Started;
	NSAIMutableJobs::GetSnapshot(UpdateJobId, Started);
	TestTrue(TEXT("update job kind"), Started.Kind == TEXT("update"));
	FString CancelError;
	TestFalse(TEXT("update jobs cannot be cancelled"), NSAIMutableJobs::Cancel(UpdateJobId, false, CancelError) && !Started.bFinished);

	// The Mutable system finishes updates from its own tick; wait on the engine loop instead of blocking.
	const TSharedRef<TStrongObjectPtr<UCustomizableObject>> SharedObject = MakeShared<TStrongObjectPtr<UCustomizableObject>>(MoveTemp(KeepObject));
	const TSharedRef<TStrongObjectPtr<UCustomizableObjectInstance>> SharedInstance = MakeShared<TStrongObjectPtr<UCustomizableObjectInstance>>(MoveTemp(KeepInstance));
	const double Deadline = FPlatformTime::Seconds() + 90.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, UpdateJobId, SharedObject, SharedInstance, Deadline]() -> bool
	{
		if (!NSAIMutableJobs::IsFinished(UpdateJobId) && FPlatformTime::Seconds() < Deadline)
		{
			return false;
		}
		FJobSnapshot Job;
		NSAIMutableJobs::GetSnapshot(UpdateJobId, Job);
		if (!Job.bFinished)
		{
			AddWarning(TEXT("Not exercised: the instance update on an uncompiled object did not finish within 90 s (auto-compile setting may be compiling)"));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("update on uncompiled object fails (%s / %s)"), *Job.Status, *Job.UpdateResult), Job.Status == TEXT("failed"));
			TestTrue(TEXT("update_result is an Error* value"), Job.UpdateResult.StartsWith(TEXT("Error")));
			AddInfo(FString::Printf(TEXT("update_result=%s error='%s'"), *Job.UpdateResult, *Job.Error));
		}
		ReleaseProbe(*SharedObject);
		SharedInstance->Reset();
		return true;
	}));
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.Mutable.PersistentInstanceUndoRedo (needs a compiled sample)
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutablePersistentInstanceUndoRedoTest, "NeoStack.Mutable.PersistentInstanceUndoRedo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutablePersistentInstanceUndoRedoTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIMutableJobs::IsAvailable(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("Not exercised: needs GEditor with no active transaction"));
		return true;
	}
	UCustomizableObject* Sample = FindCompiledSampleObject();
	if (!Sample)
	{
		AddWarning(TEXT("Not exercised: Mutable sample Customizable Object required (no compiled UCustomizableObject with parameters under /Game); instance setters early-out on uncompiled objects"));
		return true;
	}
	FString BoolName;
	FString FloatName;
	for (int32 Index = 0; Index < Sample->GetParameterCount(); ++Index)
	{
		const FString Name = Sample->GetParameterName(Index);
		const FString Type = NSAIMutableParams::ParameterTypeName(Sample, Name);
		if (BoolName.IsEmpty() && Type == TEXT("Bool")) BoolName = Name;
		if (FloatName.IsEmpty() && Type == TEXT("Float")) FloatName = Name;
	}
	if (BoolName.IsEmpty() && FloatName.IsEmpty())
	{
		AddWarning(FString::Printf(TEXT("Not exercised: sample '%s' has no Bool or Float parameters"), *Sample->GetPathName()));
		return true;
	}

	const FString Suffix = UniqueSuffix();
	const FString PackagePath = FString::Printf(TEXT("/Game/_BindingTests/MU_UndoProbe_%s"), *Suffix);
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackagePath);
	UPackage* Package = CreatePackage(*PackagePath);
	if (!TestNotNull(TEXT("probe package"), Package))
	{
		return false;
	}
	UCustomizableObjectInstance* Instance = NewObject<UCustomizableObjectInstance>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
	if (!TestNotNull(TEXT("persistent instance"), Instance))
	{
		return false;
	}
	TStrongObjectPtr<UCustomizableObjectInstance> Keep(Instance);
	ON_SCOPE_EXIT
	{
		// The probe's undo/redo records still reference it; purge them before unpinning so a later
		// UndoTransaction never touches a collected object. GC collects the instance once unflagged.
		GEditor->ResetTransaction(LOCTEXT("UndoProbeReset", "Mutable undo probe"));
		Keep.Reset();
		Instance->ClearFlags(RF_Standalone | RF_Public | RF_Transactional);
		Package->SetDirtyFlag(false);
	};
	Instance->SetObject(Sample);

	sol::state Lua;
	const bool bOriginalBool = BoolName.IsEmpty() ? false : Instance->GetBoolParameterSelectedOption(BoolName);
	const float OriginalFloat = FloatName.IsEmpty() ? 0.0f : Instance->GetFloatParameterSelectedOption(FloatName);
	const bool bNewBool = !bOriginalBool;
	const float NewFloat = FMath::IsNearlyEqual(OriginalFloat, 0.5f) ? 0.25f : 0.5f;

	{
		FScopedTransaction Transaction(LOCTEXT("UndoProbe", "Mutable undo probe"));
		Instance->Modify();
		FString Error;
		NSAIMutableParams::FStagedParameter Staged;
		if (!BoolName.IsEmpty())
		{
			if (TestTrue(FString::Printf(TEXT("stage bool (%s)"), *Error), NSAIMutableParams::Stage(Instance, BoolName, sol::make_object(Lua, bNewBool), -1, Staged, Error)))
			{
				NSAIMutableParams::Apply(Instance, Staged);
			}
		}
		if (!FloatName.IsEmpty())
		{
			if (TestTrue(FString::Printf(TEXT("stage float (%s)"), *Error), NSAIMutableParams::Stage(Instance, FloatName, sol::make_object(Lua, static_cast<double>(NewFloat)), -1, Staged, Error)))
			{
				NSAIMutableParams::Apply(Instance, Staged);
			}
		}
	}
	if (!BoolName.IsEmpty()) TestTrue(TEXT("bool written"), Instance->GetBoolParameterSelectedOption(BoolName) == bNewBool);
	if (!FloatName.IsEmpty()) TestTrue(TEXT("float written"), FMath::IsNearlyEqual(Instance->GetFloatParameterSelectedOption(FloatName), NewFloat));

	TestTrue(TEXT("undo"), GEditor->UndoTransaction());
	if (!BoolName.IsEmpty()) TestTrue(TEXT("bool restored by undo"), Instance->GetBoolParameterSelectedOption(BoolName) == bOriginalBool);
	if (!FloatName.IsEmpty()) TestTrue(TEXT("float restored by undo"), FMath::IsNearlyEqual(Instance->GetFloatParameterSelectedOption(FloatName), OriginalFloat));

	TestTrue(TEXT("redo"), GEditor->RedoTransaction());
	if (!BoolName.IsEmpty()) TestTrue(TEXT("bool reapplied by redo"), Instance->GetBoolParameterSelectedOption(BoolName) == bNewBool);
	if (!FloatName.IsEmpty()) TestTrue(TEXT("float reapplied by redo"), FMath::IsNearlyEqual(Instance->GetFloatParameterSelectedOption(FloatName), NewFloat));
	return true;
}

// ---------------------------------------------------------------------------
// NeoStack.Mutable.BakeArgumentValidation
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableBakeArgumentValidationTest, "NeoStack.Mutable.BakeArgumentValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutableBakeArgumentValidationTest::RunTest(const FString& Parameters)
{
	FString Reason;
	if (!NSAIMutableJobs::IsAvailable(Reason))
	{
		AddWarning(FString::Printf(TEXT("Not exercised: %s"), *Reason));
		return true;
	}
	const FString Suffix = UniqueSuffix();
	UCustomizableObject* Object = CreateFactoryObject(*this, FString::Printf(TEXT("/Temp/NSAIMutable_Bake_%s"), *Suffix),
		FString::Printf(TEXT("CO_Bake_%s"), *Suffix), RF_Public | RF_Standalone | RF_Transactional);
	if (!Object)
	{
		return false;
	}
	TStrongObjectPtr<UCustomizableObject> Keep(Object);
	ON_SCOPE_EXIT { ReleaseProbe(Keep); };
	UCustomizableObjectInstance* Instance = Object->CreateInstance();
	TStrongObjectPtr<UCustomizableObjectInstance> KeepInstance(Instance);
	UCustomizableObjectInstance* Orphan = NewObject<UCustomizableObjectInstance>();
	TStrongObjectPtr<UCustomizableObjectInstance> KeepOrphan(Orphan);

	FString Error;
	NSAIMutableJobs::FBakeOptions Options;
	TestEqual(TEXT("empty output_path refused"), NSAIMutableJobs::StartBake(Instance, Options, Error), 0);
	TestTrue(TEXT("empty output_path error"), Error.Contains(TEXT("output_path")));
	Error.Reset();
	Options.OutputPath = TEXT("Game/NoLeadingSlash");
	TestEqual(TEXT("relative output_path refused"), NSAIMutableJobs::StartBake(Instance, Options, Error), 0);
	TestTrue(TEXT("relative output_path error"), Error.Contains(TEXT("leading slash")));
	Error.Reset();
	Options.OutputPath = TEXT("/Game/_BindingTests/Trailing/");
	TestEqual(TEXT("trailing slash refused"), NSAIMutableJobs::StartBake(Instance, Options, Error), 0);
	Error.Reset();
	Options.OutputPath = FString::Printf(TEXT("/Game/_BindingTests/MutableBakeProbe_%s"), *Suffix);
	TestEqual(TEXT("instance without object refused"), NSAIMutableJobs::StartBake(Orphan, Options, Error), 0);
	TestTrue(TEXT("orphan bake error"), Error.Contains(TEXT("no Customizable Object")));
	Error.Reset();
	TestEqual(TEXT("null instance refused"), NSAIMutableJobs::StartBake(nullptr, Options, Error), 0);
	TestFalse(TEXT("no bake is in flight after refusals"), NSAIMutableJobs::IsBakeInFlight());

	// A real bake of the base-node-only object would abort after its compile stage and leave the engine's
	// static single-flight guard set for the rest of the session (CustomizableObjectInstanceBakingUtils.cpp:354-369),
	// so the concurrency refusal is only exercised with a sample object.
	AddWarning(TEXT("Not exercised: concurrent-bake refusal and live bake need a compiled Mutable sample Customizable Object"));
	return true;
}

#undef LOCTEXT_NAMESPACE

#else // !WITH_NSAI_MUTABLE_INTEGRATION

// ---------------------------------------------------------------------------
// NeoStack.Mutable.UnsupportedStub (Mutable plugin missing or UE < 5.7)
// ---------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableUnsupportedStubTest, "NeoStack.Mutable.UnsupportedStub",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMutableUnsupportedStubTest::RunTest(const FString& Parameters)
{
	// The module compiled as the empty stub: no mutable_* globals exist and the Lua suite skips.
	AddWarning(TEXT("Not exercised: NSAI_Mutable_Integration compiled as a stub (Mutable plugin unavailable or engine older than 5.7)"));
	return true;
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION

#endif // WITH_DEV_AUTOMATION_TESTS
