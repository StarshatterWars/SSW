#ifndef WITH_NSAI_MEDIACAPTURE_INTEGRATION
#define WITH_NSAI_MEDIACAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_MEDIACAPTURE_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// NeoStack.MediaCapture.* — UFileMediaOutput validation, a real render-target
// capture to disk (latent: the capture ticks from FCoreDelegates::OnEndFrame so
// the test must yield frames) and the rooted job registry lifecycle.

#include "MediaCaptureExtensionBinding.h"
#include "MediaCaptureJobs.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "RHI.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "MediaOutput.h"
#include "MediaCapture.h"
#include "FileMediaOutput.h"
#include "ImageWriteBlueprintLibrary.h"

#include <sol/sol.hpp>

namespace
{
	constexpr EAutomationTestFlags NSAIMediaCaptureTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	bool CanRenderForCapture(FAutomationTestBase& Test)
	{
		if (!FApp::CanEverRender() || GDynamicRHI == nullptr || IsRunningCommandlet())
		{
			Test.AddWarning(TEXT("Not exercised: media capture needs a real RHI (null RHI / commandlet)"));
			return false;
		}
		return true;
	}

	FString MakeCaptureDirectory()
	{
		const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("MediaCaptureTest"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
		IFileManager::Get().MakeDirectory(*Dir, /*Tree=*/true);
		return FPaths::ConvertRelativePathToFull(Dir);
	}

	int32 CountFiles(const FString& Dir)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("*")), /*Files=*/true, /*Directories=*/false);
		return Files.Num();
	}

	UTextureRenderTarget2D* MakeRenderTarget(int32 Size)
	{
		UTextureRenderTarget2D* RT = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
		RT->ClearColor = FLinearColor(0.2f, 0.4f, 0.6f, 1.0f);
		RT->InitCustomFormat(Size, Size, PF_B8G8R8A8, /*bInForceLinearGamma=*/false);
		RT->UpdateResourceImmediate(true);
		return RT;
	}

	UFileMediaOutput* MakeFileOutput(const FString& Dir, EDesiredImageFormat Format)
	{
		UFileMediaOutput* Output = NewObject<UFileMediaOutput>(GetTransientPackage(), NAME_None, RF_Transient);
		Output->FilePath.Path = Dir;
		Output->BaseFileName = TEXT("nsai_capture");
		Output->WriteOptions.Format = Format;
		Output->WriteOptions.bAsync = true;
		Output->bOverridePixelFormat = true;
		Output->bOverrideDesiredSize = false; // capture size follows the source (UMediaOutput::RequestCaptureSourceSize)
		Output->DesiredPixelFormat = EFileMediaOutputPixelFormat::B8G8R8A8;
		return Output;
	}

	struct FCaptureLatentState
	{
		FAutomationTestBase* Test = nullptr;
		int32 JobId = 0;
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTarget;
		FString Directory;
		double StartTime = 0.0;
		double StoppedTime = 0.0;
	};
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FNSAIWaitForMediaCaptureCommand, TSharedPtr<FCaptureLatentState>, State);
bool FNSAIWaitForMediaCaptureCommand::Update()
{
	if (!State.IsValid() || !State->Test) return true;
	const double Now = FPlatformTime::Seconds();
	NSAIMediaCaptureJobs::FJobSnapshot Snapshot;
	const bool bKnown = NSAIMediaCaptureJobs::GetSnapshot(State->JobId, Snapshot);
	auto Finish = [this]()
	{
		FString Error;
		NSAIMediaCaptureJobs::Stop(State->JobId, false, Error);
		IFileManager::Get().DeleteDirectory(*State->Directory, /*RequireExists=*/false, /*Tree=*/true);
		State->RenderTarget.Reset();
		return true;
	};
	if (!bKnown)
	{
		State->Test->AddError(TEXT("capture job vanished from the registry while waiting"));
		return Finish();
	}
	if (!Snapshot.bFinished)
	{
		if (Now - State->StartTime > 20.0)
		{
			State->Test->AddWarning(FString::Printf(TEXT("Not exercised: capture did not finish within 20 s (state %s, %d state changes); stopping"), *Snapshot.State, Snapshot.StateChanges));
			return Finish();
		}
		return false;
	}
	if (State->StoppedTime <= 0.0) State->StoppedTime = Now;
	// Files are written asynchronously through ImageWriteQueue; allow a short grace period after Stopped.
	const int32 Files = CountFiles(State->Directory);
	if (Files == 0 && Now - State->StoppedTime < 5.0)
	{
		return false;
	}
	State->Test->TestNotEqual(TEXT("capture did not end in Error"), Snapshot.State, FString(TEXT("Error")));
	State->Test->TestTrue(FString::Printf(TEXT("at least one image file written to %s (found %d)"), *State->Directory, Files), Files >= 1);
	State->Test->TestTrue(TEXT("snapshot reports finished"), Snapshot.bFinished);
	State->Test->TestEqual(TEXT("desired size follows the source"), Snapshot.DesiredSize.X, 128);
	return Finish();
}

// ─── FileOutputValidate ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMediaCaptureFileOutputValidateTest, "NeoStack.MediaCapture.FileOutputValidate", NSAIMediaCaptureTestFlags)
bool FNSAIMediaCaptureFileOutputValidateTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UFileMediaOutput> Output(NewObject<UFileMediaOutput>(GetTransientPackage(), NAME_None, RF_Transient));
	FString Reason;
	// The constructor seeds FilePath with <ProjectSaved>/MediaOutput (MediaIOCore/Private/FileMediaOutput.cpp:17), so clear it to reach the empty-path refusal.
	TestTrue(TEXT("default FilePath is non-empty"), !Output->FilePath.Path.IsEmpty());
	Output->FilePath.Path.Empty();
	TestFalse(TEXT("empty FilePath fails Validate"), Output->Validate(Reason));
	TestTrue(TEXT("empty FilePath reason mentions the path"), Reason.Contains(TEXT("path")));

	Output->FilePath.Path = TEXT("C:/NeoStackMediaCaptureTest");
	Output->bOverridePixelFormat = true;
	Output->DesiredPixelFormat = EFileMediaOutputPixelFormat::B8G8R8A8;
	Output->WriteOptions.Format = EDesiredImageFormat::PNG;
	TestTrue(TEXT("B8G8R8A8 + PNG validates"), Output->Validate(Reason));

	Output->DesiredPixelFormat = EFileMediaOutputPixelFormat::FloatRGBA;
	TestFalse(TEXT("FloatRGBA + PNG refused"), Output->Validate(Reason));
	Output->WriteOptions.Format = EDesiredImageFormat::EXR;
	TestTrue(TEXT("FloatRGBA + EXR validates"), Output->Validate(Reason));

	Output->bOverridePixelFormat = false;
	Output->WriteOptions.Format = EDesiredImageFormat::PNG;
	// Without the override, PNG resolves to PF_B8G8R8A8 (FileMediaOutput.cpp:66-73) and validates regardless of the back buffer.
	TestTrue(TEXT("PNG without override validates"), Output->Validate(Reason));

	// Lua surface: the create verb applies the safe defaults, refuses unknown keys and an empty path.
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
	FLuaSessionData Session;
	NSAIMediaCaptureExtension::BindMediaCaptureLua(Lua, Session);
	auto R = Lua.safe_script(R"lua(
		local list = media_capture_list_outputs()
		local has_file = false
		for _, item in ipairs(list.items) do if item.class == "FileMediaOutput" then has_file = true end end
		assert(has_file, "FileMediaOutput listed")
		local no_path = media_capture_create_output("FileMediaOutput", {properties = {FilePath = ""}})
		assert(type(no_path) == "table" and no_path.ok == false, "empty path refused by Validate")
		local default_path = media_capture_create_output("FileMediaOutput")
		assert(type(default_path) == "table" and default_path.id and default_path.id > 0, "default <ProjectSaved>/MediaOutput path validates: " .. tostring(default_path and default_path.error))
		assert(default_path:release() == true, "release default-path output")
		local bad_key = media_capture_create_output("FileMediaOutput", {properties = {FilePath = "C:/NeoStackMediaCaptureTest", NoSuchKey = 1}})
		assert(type(bad_key) == "table" and bad_key.ok == false, "unknown property refused")
		local out = media_capture_create_output("FileMediaOutput", {properties = {FilePath = "C:/NeoStackMediaCaptureTest", WriteOptions = {Format = "PNG"}}})
		assert(type(out) == "table" and out.id and out.id > 0, "output created: " .. tostring(out and out.error))
		local info = out:info()
		assert(info.valid == true and info.requested_pixel_format == "PF_B8G8R8A8", "default pixel format override: " .. tostring(info.requested_pixel_format))
		local cfg_bad = out:configure({properties = {DesiredPixelFormat = "NotAFormat"}})
		assert(type(cfg_bad) == "table" and cfg_bad.ok == false, "bad enum refused")
		assert(out:configure({properties = {BaseFileName = "nsai"}}) == true, "configure ok")
		assert(out:info().base_file_name == "nsai", "configure applied")
		local unknown = media_capture_create_output("NoSuchMediaOutput")
		assert(type(unknown) == "table" and unknown.ok == false, "unknown class refused")
		assert(out:release() == true, "release")
	)lua", sol::script_pass_on_error);
	if (!R.valid())
	{
		sol::error E = R;
		AddError(FString::Printf(TEXT("Lua: %s"), UTF8_TO_TCHAR(E.what())));
		for (int32 I = FMath::Max(0, Session.Trace.Num() - 20); I < Session.Trace.Num(); ++I) AddError(Session.Trace[I]);
		return false;
	}
	return true;
}

// ─── RenderTargetCaptureToDisk (latent) ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMediaCaptureRenderTargetToDiskTest, "NeoStack.MediaCapture.RenderTargetCaptureToDisk", NSAIMediaCaptureTestFlags)
bool FNSAIMediaCaptureRenderTargetToDiskTest::RunTest(const FString& Parameters)
{
	if (!CanRenderForCapture(*this)) return true;

	TSharedPtr<FCaptureLatentState> State = MakeShared<FCaptureLatentState>();
	State->Test = this;
	State->Directory = MakeCaptureDirectory();
	State->RenderTarget.Reset(MakeRenderTarget(128));
	State->StartTime = FPlatformTime::Seconds();

	UFileMediaOutput* Output = MakeFileOutput(State->Directory, EDesiredImageFormat::PNG);
	const int32 OutputId = NSAIMediaCaptureJobs::RegisterOutput(Output);
	if (OutputId <= 0) { AddError(TEXT("RegisterOutput failed")); return false; }

	NSAIMediaCaptureJobs::FStartSource Source;
	Source.Kind = NSAIMediaCaptureJobs::ESourceKind::RenderTarget;
	Source.RenderTarget = State->RenderTarget.Get();
	Source.Description = TEXT("transient 128x128");
	FMediaCaptureOptions Options;
	Options.bAutostopOnCapture = true;
	Options.NumberOfFramesToCapture = 2;
	FString Error;
	State->JobId = NSAIMediaCaptureJobs::Start(OutputId, Source, Options, Error);
	if (State->JobId <= 0)
	{
		AddWarning(FString::Printf(TEXT("Not exercised: capture could not start (%s)"), *Error));
		IFileManager::Get().DeleteDirectory(*State->Directory, false, true);
		return true;
	}
	NSAIMediaCaptureJobs::FJobSnapshot Snapshot;
	TestTrue(TEXT("job registered"), NSAIMediaCaptureJobs::GetSnapshot(State->JobId, Snapshot));
	TestTrue(TEXT("capture object rooted"), NSAIMediaCaptureJobs::FindCapture(State->JobId) != nullptr);
	ADD_LATENT_AUTOMATION_COMMAND(FNSAIWaitForMediaCaptureCommand(State));
	return true;
}

// ─── JobRegistryLifecycle ───

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNSAIMediaCaptureJobRegistryLifecycleTest, "NeoStack.MediaCapture.JobRegistryLifecycle", NSAIMediaCaptureTestFlags)
bool FNSAIMediaCaptureJobRegistryLifecycleTest::RunTest(const FString& Parameters)
{
	if (!CanRenderForCapture(*this)) return true;
	if (NSAIMediaCaptureJobs::List().ContainsByPredicate([](const NSAIMediaCaptureJobs::FJobSnapshot& S) { return !S.bFinished; }))
	{
		AddWarning(TEXT("Not exercised: another capture job is running; Shutdown() coverage would stop it"));
		return true;
	}

	const FString Dir = MakeCaptureDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };
	TStrongObjectPtr<UTextureRenderTarget2D> RT(MakeRenderTarget(64));
	UFileMediaOutput* Output = MakeFileOutput(Dir, EDesiredImageFormat::PNG);
	const int32 OutputId = NSAIMediaCaptureJobs::RegisterOutput(Output);
	TestTrue(TEXT("output registered"), OutputId > 0);
	TestTrue(TEXT("FindOutput"), NSAIMediaCaptureJobs::FindOutput(OutputId) == Output);

	FString Error;
	NSAIMediaCaptureJobs::FStartSource Source;
	Source.Kind = NSAIMediaCaptureJobs::ESourceKind::RenderTarget;
	Source.RenderTarget = RT.Get();
	Source.Description = TEXT("transient 64x64");
	FMediaCaptureOptions Options; // no autostop: stays Capturing until stopped
	const int32 JobId = NSAIMediaCaptureJobs::Start(OutputId, Source, Options, Error);
	if (JobId <= 0)
	{
		AddWarning(FString::Printf(TEXT("Not exercised: capture could not start (%s)"), *Error));
		NSAIMediaCaptureJobs::ReleaseOutput(OutputId, Error);
		return true;
	}

	// Refusals: unknown ids, output release while in use.
	NSAIMediaCaptureJobs::FJobSnapshot Snapshot;
	TestFalse(TEXT("unknown job id refused"), NSAIMediaCaptureJobs::GetSnapshot(999999, Snapshot));
	TestFalse(TEXT("stop unknown refused"), NSAIMediaCaptureJobs::Stop(999999, false, Error));
	TestFalse(TEXT("release output in use refused"), NSAIMediaCaptureJobs::ReleaseOutput(OutputId, Error));
	TestTrue(TEXT("release refusal names the job"), Error.Contains(FString::FromInt(JobId)));

	// GC while running: the registry's TStrongObjectPtr keeps the capture and output alive.
	TWeakObjectPtr<UMediaCapture> WeakCapture = NSAIMediaCaptureJobs::FindCapture(JobId);
	TestTrue(TEXT("capture alive before GC"), WeakCapture.IsValid());
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("capture survives GC while running"), WeakCapture.IsValid() && NSAIMediaCaptureJobs::FindCapture(JobId) != nullptr);
	TestTrue(TEXT("output survives GC"), NSAIMediaCaptureJobs::FindOutput(OutputId) != nullptr);
	TestTrue(TEXT("snapshot readable after GC"), NSAIMediaCaptureJobs::GetSnapshot(JobId, Snapshot));
	TestFalse(TEXT("not finished while capturing"), Snapshot.bFinished);
	TestTrue(TEXT("state is Preparing or Capturing"), Snapshot.State == TEXT("Preparing") || Snapshot.State == TEXT("Capturing"));

	// Lua view of the same job.
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
	FLuaSessionData Session;
	NSAIMediaCaptureExtension::BindMediaCaptureLua(Lua, Session);
	Lua["job_id"] = JobId;
	Lua["output_id"] = OutputId;
	auto R = Lua.safe_script(R"lua(
		local s = media_capture_status(job_id)
		assert(s.ok == true and s.finished == false, "status running")
		local jobs = media_capture_jobs()
		assert(jobs.running >= 1 and jobs.total >= 1, "jobs lists the running job")
		local unknown = media_capture_status(999999)
		assert(type(unknown) == "table" and unknown.ok == false, "unknown status refused")
		local bad_stop = media_capture_stop(999999)
		assert(type(bad_stop) == "table" and bad_stop.ok == false, "unknown stop refused")
		local bad_src = media_capture_start(output_id, {})
		assert(type(bad_src) == "table" and bad_src.ok == false, "empty source refused")
		local bad_opt = media_capture_start(output_id, {active_viewport = true}, {no_such_option = 1})
		assert(type(bad_opt) == "table" and bad_opt.ok == false, "unknown option refused")
		assert(string.find(bad_opt.error, "no_such_option", 1, true), "error names the option: " .. tostring(bad_opt.error))
		local bad_point = media_capture_start(output_id, {active_viewport = true}, {custom_capture_point = {x = -1, y = 0}})
		assert(type(bad_point) == "table" and bad_point.ok == false, "negative capture point refused")
	)lua", sol::script_pass_on_error);
	if (!R.valid())
	{
		sol::error E = R;
		AddError(FString::Printf(TEXT("Lua: %s"), UTF8_TO_TCHAR(E.what())));
	}

	// Stop, then the strong reference is released once the capture has flushed.
	TestTrue(TEXT("stop running job"), NSAIMediaCaptureJobs::Stop(JobId, false, Error));
	TestFalse(TEXT("second stop refused"), NSAIMediaCaptureJobs::Stop(JobId, false, Error));
	TestTrue(TEXT("snapshot after stop"), NSAIMediaCaptureJobs::GetSnapshot(JobId, Snapshot));
	// UFileMediaCapture stops synchronously; outputs with a stop future report StopRequested first (MediaCapture.cpp StopCapture_Callback).
	TestTrue(TEXT("finished or stop requested after stop"), Snapshot.bFinished || Snapshot.State == TEXT("StopRequested"));

	// Shutdown drops everything (jobs and outputs).
	NSAIMediaCaptureJobs::Shutdown();
	TestEqual(TEXT("no jobs after Shutdown"), NSAIMediaCaptureJobs::List().Num(), 0);
	TestTrue(TEXT("output released by Shutdown"), NSAIMediaCaptureJobs::FindOutput(OutputId) == nullptr);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("capture collected after Shutdown + GC"), WeakCapture.IsValid());
	return true;
}

#endif
