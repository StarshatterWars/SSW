// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatRuntimeInstall.h"

#include "ACPSettings.h"
#include "AgentRuntime/SidecarPaths.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreMisc.h"
#include "NeoTelemetry.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatRuntimeInstall"

namespace NeoStackNativeChat
{
namespace Bundle = NeoStackRuntimeBundle;
namespace Install = NeoStackRuntimeInstall;

namespace
{
	/** "https://gateway.neostack.dev/x" → "gateway.neostack.dev". */
	FString HostOf(const FString& Url)
	{
		FString Rest = Url;
		const int32 Scheme = Rest.Find(TEXT("://"));
		if (Scheme != INDEX_NONE) Rest.RightChopInline(Scheme + 3);
		int32 Slash = INDEX_NONE;
		if (Rest.FindChar(TEXT('/'), Slash)) Rest.LeftInline(Slash);
		return Rest;
	}

	FText FailureText(const Install::FResult& Failure, const FString& PluginVersion)
	{
		const FFormatNamedArguments Version{{TEXT("Version"), FText::FromString(PluginVersion)}};
		switch (Failure.Failure)
		{
		case Install::EFailure::Offline:
			return LOCTEXT("FailureOffline3a91c2", "NeoStack could not reach the download server. Check your connection, proxy or firewall, then try again.");
		case Install::EFailure::Timeout:
			return LOCTEXT("FailureTimeout7c04be", "The download timed out. Try again.");
		case Install::EFailure::Http:
			return FText::Format(LOCTEXT("FailureHttp51d8f0", "The download server answered with an error ({Status}). Try again in a few minutes."),
				FFormatNamedArguments{{TEXT("Status"), FText::AsNumber(Failure.HttpStatus, &FNumberFormattingOptions::DefaultNoGrouping())}});
		case Install::EFailure::NotPublished:
			return FText::Format(LOCTEXT("FailureNotPublished9e27a4", "No runtime is published for NeoStack {Version} on this platform. If this is a local or development build, open Settings, then Advanced, then Developer overrides, and set the agent runtime executable."), Version);
		case Install::EFailure::Revoked:
			return FText::Format(LOCTEXT("FailureRevokedb6103d", "NeoStack {Version} was withdrawn. Update the plugin to continue."), Version);
		case Install::EFailure::BadManifest:
		case Install::EFailure::WrongVersion:
		case Install::EFailure::WrongPlatform:
		case Install::EFailure::FileMismatch:
			return LOCTEXT("FailureVerification2f7e95", "The download did not pass its signature check, so nothing was installed. Try again. If it keeps happening, contact NeoStack support.");
		case Install::EFailure::BlockedBySystem:
			return LOCTEXT("FailureBlockedc48a16", "The runtime downloaded and verified, but your system would not let it start. Security software may be blocking it. Allow NeoStack there, then try again.");
		case Install::EFailure::DiskFull:
			return LOCTEXT("FailureDiskFull80b3e7", "There is not enough free disk space to install the runtime.");
		case Install::EFailure::Unwritable:
			return LOCTEXT("FailureUnwritabled15c69", "NeoStack could not write to its data folder. Check the folder's permissions, then try again.");
		case Install::EFailure::UnsupportedPlatform:
			return LOCTEXT("FailureUnsupported6a0f32", "The NeoStack runtime is not available for this platform.");
		case Install::EFailure::Cancelled:
			// Only reaches the screen when the worker never ran.
			return LOCTEXT("FailureWorkerBusye92d7b", "The installer could not start because NeoStack is busy. Try again shortly.");
		case Install::EFailure::None:
			break;
		}
		return FText();
	}

	/** A retry cannot fix these. */
	bool IsFinal(Install::EFailure Failure)
	{
		return Failure == Install::EFailure::Revoked || Failure == Install::EFailure::UnsupportedPlatform;
	}
}

bool NativeRuntimeResolves(bool bOverrideConfigured, bool bHostFound, bool bBridgeFound)
{
	return bOverrideConfigured || (bHostFound && bBridgeFound);
}

namespace
{
	bool RuntimeResolvesNow()
	{
		const UACPSettings* Settings = UACPSettings::Get();
		const bool bOverride = (Settings && !Settings->SharedRuntimeSidecarPath.FilePath.IsEmpty())
			|| !FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_HOSTD_PATH")).IsEmpty();
#if PLATFORM_WINDOWS
		const TCHAR* Host = TEXT("neostack-agent-hostd.exe");
		const TCHAR* Bridge = TEXT("neostack-bridge.exe");
#else
		const TCHAR* Host = TEXT("neostack-agent-hostd");
		const TCHAR* Bridge = TEXT("neostack-bridge");
#endif
		return NativeRuntimeResolves(bOverride, !NeoStackSidecarPaths::FindBundledFile(Host).IsEmpty(),
			!NeoStackSidecarPaths::FindBundledFile(Bridge).IsEmpty());
	}
}

FNativeRuntimeInstallView FormatNativeRuntimeInstall(const FNativeRuntimeInstallFacts& Facts)
{
	FNativeRuntimeInstallView View;
	const bool bResolved = Facts.bRuntimeResolves || Facts.State == Bundle::EState::NotNeeded || Facts.State == Bundle::EState::Ready;
	if (bResolved && !Facts.bInstalling) return View;

	const bool bRepair = Facts.State == Bundle::EState::Damaged;
	View.Title = bRepair ? LOCTEXT("TitleRepair1c7d40", "Repair the NeoStack runtime") : LOCTEXT("TitleInstall5e83a9", "Install the NeoStack runtime");
	View.Body = bRepair
		? LOCTEXT("BodyRepair0b94f6", "The installed runtime no longer matches its signature. Security software may have changed or removed it. Repair downloads a fresh copy and checks it again.")
		: FText::Format(LOCTEXT("BodyInstall73ce18", "This build of NeoStack ships as source code, so it does not include the agent runtime. NeoStack downloads it once from {Host}, about 15 MB, and checks its signature before anything runs. All your projects share it."),
			FFormatNamedArguments{{TEXT("Host"), FText::FromString(Facts.DownloadHost)}});

	if (Facts.bInstalling)
	{
		View.Gate = ENativeRuntimeGate::Installing;
		View.bCanCancel = !Facts.bCancelRequested;
		if (Facts.bCancelRequested)
		{
			View.Detail = LOCTEXT("DetailCancelinga07f53", "Canceling...");
		}
		else if (Facts.BytesTotal <= 0)
		{
			View.Detail = LOCTEXT("DetailContacting48e1bd", "Contacting NeoStack...");
		}
		else if (Facts.BytesDone >= Facts.BytesTotal)
		{
			View.Detail = LOCTEXT("DetailVerifying96b20c", "Verifying and installing...");
			View.Fraction = 1.0f;
		}
		else
		{
			View.Detail = FText::Format(LOCTEXT("DetailDownloadingf3a865", "Downloading: {Done} of {Total}"), FFormatNamedArguments{
				{TEXT("Done"), FText::AsMemory(uint64(Facts.BytesDone), EMemoryUnitStandard::SI)},
				{TEXT("Total"), FText::AsMemory(uint64(Facts.BytesTotal), EMemoryUnitStandard::SI)}});
			View.Fraction = float(double(Facts.BytesDone) / double(Facts.BytesTotal));
		}
		return View;
	}
	if (Facts.LastFailure.IsSet() && !Facts.LastFailure->Succeeded()
		&& !(Facts.LastFailure->Failure == Install::EFailure::Cancelled && Facts.LastFailure->Detail.IsEmpty()))
	{
		View.Gate = ENativeRuntimeGate::Failed;
		View.Detail = FailureText(*Facts.LastFailure, Facts.PluginVersion);
		View.bPointsToSettings = Facts.LastFailure->Failure == Install::EFailure::NotPublished;
		if (!IsFinal(Facts.LastFailure->Failure)) View.PrimaryLabel = LOCTEXT("ActionRetryd80c47", "Try again");
		return View;
	}
	if (Facts.State == Bundle::EState::Checking)
	{
		View.Gate = ENativeRuntimeGate::Checking;
		View.Detail = LOCTEXT("DetailChecking2e6fa1", "Checking the NeoStack runtime...");
		return View;
	}
	View.Gate = bRepair ? ENativeRuntimeGate::Repair : ENativeRuntimeGate::Offer;
	View.PrimaryLabel = bRepair ? LOCTEXT("ActionRepair64f0d9", "Repair runtime") : LOCTEXT("ActionInstallb27a3e", "Install runtime");
	return View;
}

bool FNativeRuntimeInstallOperation::Start(FNativeChatBackgroundJobs& Jobs, const Install::FInput& Input, FWorker Worker)
{
	check(IsInGameThread());
	if (bStopped || bPending || !Jobs.IsRunning()) return false;
	Scope.Reset();
	Cancelled = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	Done = MakeShared<std::atomic<int64>, ESPMode::ThreadSafe>(0);
	Total = MakeShared<std::atomic<int64>, ESPMode::ThreadSafe>(0);
	Result.Reset();
	bPending = true;
	bCancelRequested = false;
	Future = Jobs.Submit<Install::FResult>(Scope, [Input, Worker = MoveTemp(Worker), Flag = Cancelled, DoneBytes = Done, TotalBytes = Total]
		(const FBackgroundJobCancellation& Cancellation)
	{
		auto IsCancelled = [&] { return Flag->load() || Cancellation.IsCancelled(); };
		auto OnProgress = [&](const Install::FProgress& Progress)
		{
			DoneBytes->store(Progress.BytesDone);
			TotalBytes->store(Progress.BytesTotal);
		};
		if (Worker) return Worker(Input, IsCancelled, OnProgress);
		const Install::FHost Host = Install::MakeDefaultHost();
		return Install::Execute(Input, Host, IsCancelled, OnProgress);
	});
	return true;
}

bool FNativeRuntimeInstallOperation::Poll()
{
	check(IsInGameThread());
	if (!bPending || bStopped || !Future.IsValid() || !Future.IsReady()) return false;
	TOptional<Install::FResult> Completed = Future.Get();
	Future = {};
	bPending = false;
	if (Completed.IsSet())
	{
		Result = MoveTemp(Completed);
	}
	else
	{
		// The pool refused or dropped the job: nothing ran, nothing changed.
		Install::FResult Dropped;
		Dropped.Failure = Install::EFailure::Cancelled;
		if (!bCancelRequested) Dropped.Detail = TEXT("worker_unavailable");
		Result = MoveTemp(Dropped);
	}
	return true;
}

void FNativeRuntimeInstallOperation::Cancel()
{
	check(IsInGameThread());
	if (!bPending || bStopped) return;
	bCancelRequested = true;
	if (Cancelled) Cancelled->store(true);
	// Not the job scope: an install that published before it saw the flag is a
	// success, and cancelling the scope would throw its result away.
}

void FNativeRuntimeInstallOperation::Shutdown()
{
	if (bStopped) return;
	if (Cancelled) Cancelled->store(true);
	Scope.Cancel();
	bPending = false;
	bStopped = true;
	Future = {};
}

FNativeRuntimeInstallService& FNativeRuntimeInstallService::Get()
{
	static FNativeRuntimeInstallService Instance;
	return Instance;
}

void FNativeRuntimeInstallService::Initialize()
{
	check(IsInGameThread());
	if (bInitialized) return;
	bInitialized = true;
	// Shutdown stopped the last operation for good. A module that starts again
	// in the same process (Live Coding, disable then enable) needs a fresh one,
	// or every install after it reports that NeoStack is busy.
	Operation = MakeUnique<FNativeRuntimeInstallOperation>();
	LastFailure.Reset();
	StateHandle = Bundle::OnStateChanged().AddLambda([this] { Refresh(); });
	Refresh();
}

void FNativeRuntimeInstallService::Shutdown()
{
	check(IsInGameThread());
	if (!bInitialized) return;
	bInitialized = false;
	Bundle::OnStateChanged().Remove(StateHandle);
	StateHandle.Reset();
	if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Ticker.Reset();
	Operation->Shutdown();
	// Listeners remove themselves; a module that starts again still has them.
}

FNativeRuntimeInstallFacts FNativeRuntimeInstallService::Facts() const
{
	FNativeRuntimeInstallFacts Out;
	Out.State = Bundle::State();
	Out.bRuntimeResolves = bRuntimeResolves;
#if WITH_DEV_AUTOMATION_TESTS
	if (bHasTestHooks)
	{
		if (TestHooks.State.IsSet()) Out.State = TestHooks.State.GetValue();
		if (TestHooks.bRuntimeResolves.IsSet()) Out.bRuntimeResolves = TestHooks.bRuntimeResolves.GetValue();
	}
	else if (GIsAutomationTesting)
	{
		// Every other suite builds the chat page on whatever machine runs it;
		// whether that machine has sidecars must not decide what they see.
		Out.bRuntimeResolves = true;
	}
#endif
	Out.bInstalling = Operation->IsPending();
	Out.bCancelRequested = Operation->IsCancelRequested();
	Out.BytesDone = Operation->BytesDone();
	Out.BytesTotal = Operation->BytesTotal();
	Out.LastFailure = LastFailure;
	Out.PluginVersion = PluginVersion;
	Out.DownloadHost = DownloadHost;
	return Out;
}

void FNativeRuntimeInstallService::Refresh()
{
	check(IsInGameThread());
	if (PluginVersion.IsEmpty())
	{
		const Install::FInput Input = Install::DefaultInput();
		PluginVersion = Input.Location.Version;
		DownloadHost = HostOf(Input.GatewayUrl);
	}
	bRuntimeResolves = RuntimeResolvesNow();
	NextResolveCheck = FPlatformTime::Seconds() + 2.0;
	Rebuild();
}

void FNativeRuntimeInstallService::Rebuild()
{
	const FNativeRuntimeInstallView Before = CachedView;
	CachedView = FormatNativeRuntimeInstall(Facts());
	EnsureTicker();
	const bool bSame = Before.Gate == CachedView.Gate && Before.Detail.EqualTo(CachedView.Detail) && Before.Title.EqualTo(CachedView.Title)
		&& Before.PrimaryLabel.EqualTo(CachedView.PrimaryLabel) && Before.bCanCancel == CachedView.bCanCancel && Before.Fraction == CachedView.Fraction;
	if (!bSame) Changed.Broadcast();
}

void FNativeRuntimeInstallService::EnsureTicker()
{
	// Finite: it runs while an install is pending or the step is on screen
	// (so a path override set in Settings lifts it), and stops otherwise.
	const bool bNeeded = bInitialized && (Operation->IsPending() || CachedView.Gate != ENativeRuntimeGate::Open);
	if (bNeeded && !Ticker.IsValid())
	{
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FNativeRuntimeInstallService::Poll), 0.1f);
	}
}

bool FNativeRuntimeInstallService::Poll(float)
{
	if (Operation->Poll())
	{
		const TOptional<Install::FResult>& Result = Operation->GetResult();
		const double Seconds = FPlatformTime::Seconds() - InstallStarted;
		const TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetStringField(TEXT("platform"), Bundle::CurrentPlatform());
		Props->SetBoolField(TEXT("repair"), bRepair);
		Props->SetNumberField(TEXT("duration_ms"), FMath::RoundToDouble(Seconds * 1000.0));
		if (Result.IsSet() && Result->Succeeded())
		{
			// Codes, sizes and timings only: never the directory, never a path.
			Props->SetNumberField(TEXT("bytes"), double(Result->Manifest.TotalBytes()));
			FNeoTelemetry::Get().Capture(TEXT("runtime_install_succeeded"), Props);
			LastFailure.Reset();
			Bundle::Adopt(Result->Directory);
		}
		else if (Result.IsSet())
		{
			Props->SetStringField(TEXT("failure"), Install::FailureCode(Result->Failure));
			Props->SetStringField(TEXT("detail"), Result->Detail.Left(64));
			Props->SetNumberField(TEXT("http_status"), Result->HttpStatus);
			FNeoTelemetry::Get().Capture(TEXT("runtime_install_failed"), Props);
			LastFailure = Result;
		}
		bRuntimeResolves = RuntimeResolvesNow();
		Rebuild();
	}
	else if (Operation->IsPending())
	{
		Rebuild();
	}
	else if (FPlatformTime::Seconds() >= NextResolveCheck)
	{
		Refresh();
	}
	if (!Operation->IsPending() && CachedView.Gate == ENativeRuntimeGate::Open)
	{
		Ticker.Reset();
		return false;
	}
	return true;
}

bool FNativeRuntimeInstallService::BeginInstall()
{
	check(IsInGameThread());
	if (Operation->IsPending() || CachedView.PrimaryLabel.IsEmpty()) return false;
	FNativeChatBackgroundJobs* Jobs = &GetClientSetupJobs();
	FNativeRuntimeInstallOperation::FWorker Worker;
#if WITH_DEV_AUTOMATION_TESTS
	if (bHasTestHooks)
	{
		if (TestHooks.Jobs) Jobs = TestHooks.Jobs;
		Worker = TestHooks.Worker;
	}
#endif
	bRepair = Facts().State == Bundle::EState::Damaged;
	LastFailure.Reset();
	if (!Operation->Start(*Jobs, Install::DefaultInput(), MoveTemp(Worker)))
	{
		Install::FResult Busy;
		Busy.Failure = Install::EFailure::Cancelled;
		Busy.Detail = TEXT("worker_unavailable");
		LastFailure = MoveTemp(Busy);
		Rebuild();
		return false;
	}
	InstallStarted = FPlatformTime::Seconds();
	const TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("platform"), Bundle::CurrentPlatform());
	Props->SetBoolField(TEXT("repair"), bRepair);
	FNeoTelemetry::Get().Capture(TEXT("runtime_install_started"), Props);
	Rebuild();
	return true;
}

void FNativeRuntimeInstallService::CancelInstall()
{
	check(IsInGameThread());
	Operation->Cancel();
	Rebuild();
}

#if WITH_DEV_AUTOMATION_TESTS
void FNativeRuntimeInstallService::ResetForTest() { ResetForTest(FTestHooks()); }

void FNativeRuntimeInstallService::ResetForTest(FTestHooks Hooks)
{
	check(IsInGameThread());
	Operation = MakeUnique<FNativeRuntimeInstallOperation>();
	LastFailure.Reset();
	bHasTestHooks = Hooks.State.IsSet() || Hooks.bRuntimeResolves.IsSet() || Hooks.Worker || Hooks.Jobs;
	TestHooks = MoveTemp(Hooks);
	Refresh();
}
#endif
}

#undef LOCTEXT_NAMESPACE
