// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatRuntimeInstall.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NativeChat/NativeChatMeter.h"
#include "AgentRuntime/RuntimeBundle.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#include <atomic>

namespace NativeChatRuntimeInstallTestsPrivate
{
using namespace NeoStackNativeChat;
namespace Bundle = NeoStackRuntimeBundle;
namespace Install = NeoStackRuntimeInstall;

FNativeRuntimeInstallFacts Missing()
{
	FNativeRuntimeInstallFacts Facts;
	Facts.State = Bundle::EState::Missing;
	Facts.bRuntimeResolves = false;
	Facts.PluginVersion = TEXT("4.1.0");
	Facts.DownloadHost = TEXT("gateway.example");
	return Facts;
}

Install::FResult Failure(Install::EFailure Code, int32 Status = 0, const TCHAR* Detail = TEXT(""))
{
	Install::FResult Result;
	Result.Failure = Code;
	Result.HttpStatus = Status;
	Result.Detail = Detail;
	return Result;
}

TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag, int32& Budget)
{
	if (--Budget < 0) return {};
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetAllChildren();
	for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
	{
		if (TSharedPtr<SWidget> Match = Find(Children->GetChildAt(Index), Tag, Budget)) return Match;
	}
	return {};
}
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag)
{
	int32 Budget = 4000;
	return Find(Root, Tag, Budget);
}
FText TextOf(const TSharedRef<SWidget>& Root, FName Tag)
{
	const TSharedPtr<SWidget> Widget = Find(Root, Tag);
	return Widget ? StaticCastSharedPtr<STextBlock>(Widget)->GetText() : FText();
}

/** A worker the test steers from the game thread. */
struct FSteeredWorker
{
	std::atomic<int32> Calls{ 0 };
	std::atomic<bool> bRelease{ false };
	std::atomic<bool> bSawCancel{ false };
	Install::FResult Outcome;
	int64 Total = 1000;

	FNativeRuntimeInstallOperation::FWorker Bind()
	{
		return [this](const Install::FInput&, TFunctionRef<bool()> IsCancelled, TFunctionRef<void(const Install::FProgress&)> OnProgress)
		{
			++Calls;
			OnProgress({ Total / 4, Total });
			const double Deadline = FPlatformTime::Seconds() + 10.0;
			while (!bRelease.load() && !IsCancelled() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.001f);
			if (IsCancelled()) bSawCancel.store(true);
			if (IsCancelled() && Outcome.Failure != Install::EFailure::None)
			{
				Install::FResult Cancelled;
				Cancelled.Failure = Install::EFailure::Cancelled;
				return Cancelled;
			}
			OnProgress({ Total, Total });
			return Outcome;
		};
	}
};

bool PollUntil(FNativeRuntimeInstallService& Service, TFunctionRef<bool()> Done, double Seconds = 10.0)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	while (!Done() && FPlatformTime::Seconds() < Deadline)
	{
		Service.PollForTest();
		FPlatformProcess::Sleep(0.001f);
	}
	return Done();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeInstallViewTest, "NeoStack.NativeChat.RuntimeInstall.ViewForEveryState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeInstallViewTest::RunTest(const FString&)
{
	using namespace NativeChatRuntimeInstallTestsPrivate;
	// Nothing to show whenever a runtime resolves, however it resolves.
	for (const Bundle::EState State : { Bundle::EState::NotNeeded, Bundle::EState::Ready })
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.State = State;
		TestTrue(TEXT("A resolved runtime leaves the chat page alone"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Open);
	}
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.bRuntimeResolves = true;
		TestTrue(TEXT("A path override or a bundled runtime lifts the step even with nothing downloaded"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Open);
		Facts.State = Bundle::EState::Damaged;
		TestTrue(TEXT("...and even with a damaged download"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Open);
	}
	{
		const FNativeRuntimeInstallView View = FormatNativeRuntimeInstall(Missing());
		TestTrue(TEXT("Missing offers the install"), View.Gate == ENativeRuntimeGate::Offer && !View.PrimaryLabel.IsEmpty() && !View.bCanCancel && !View.Fraction.IsSet());
		TestTrue(TEXT("The offer says where the download comes from before anything is fetched"), View.Body.ToString().Contains(TEXT("gateway.example")));
		TestTrue(TEXT("The offer has a title and no error"), !View.Title.IsEmpty() && View.Detail.IsEmpty());
	}
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.State = Bundle::EState::Damaged;
		const FNativeRuntimeInstallView Repair = FormatNativeRuntimeInstall(Facts);
		const FNativeRuntimeInstallView Offer = FormatNativeRuntimeInstall(Missing());
		TestTrue(TEXT("Damaged offers a repair, in different words from a first install"),
			Repair.Gate == ENativeRuntimeGate::Repair && !Repair.Title.EqualTo(Offer.Title) && !Repair.Body.EqualTo(Offer.Body) && !Repair.PrimaryLabel.EqualTo(Offer.PrimaryLabel));
	}
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.State = Bundle::EState::Checking;
		const FNativeRuntimeInstallView View = FormatNativeRuntimeInstall(Facts);
		TestTrue(TEXT("Checking shows no action: there is nothing to decide yet"), View.Gate == ENativeRuntimeGate::Checking && View.PrimaryLabel.IsEmpty() && !View.Detail.IsEmpty());
	}
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.bInstalling = true;
		FNativeRuntimeInstallView View = FormatNativeRuntimeInstall(Facts);
		TestTrue(TEXT("Before the size is known there is no fraction, never a fake zero"), View.Gate == ENativeRuntimeGate::Installing && !View.Fraction.IsSet() && View.bCanCancel && View.PrimaryLabel.IsEmpty());
		Facts.BytesTotal = 1000; Facts.BytesDone = 250;
		View = FormatNativeRuntimeInstall(Facts);
		TestTrue(TEXT("Mid-download reports a quarter"), View.Fraction.IsSet() && FMath::IsNearlyEqual(View.Fraction.GetValue(), 0.25f));
		const FText Downloading = View.Detail;
		Facts.BytesDone = 1000;
		View = FormatNativeRuntimeInstall(Facts);
		TestTrue(TEXT("A finished download says it is verifying, not downloading"), View.Fraction.IsSet() && View.Fraction.GetValue() == 1.0f && !View.Detail.EqualTo(Downloading));
		Facts.bCancelRequested = true;
		View = FormatNativeRuntimeInstall(Facts);
		TestTrue(TEXT("A requested cancel cannot be requested twice"), View.Gate == ENativeRuntimeGate::Installing && !View.bCanCancel);
		Facts.bRuntimeResolves = true; Facts.bCancelRequested = false;
		TestTrue(TEXT("An install in flight stays on screen until it reports"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Installing);
	}

	// Every failure a user can meet has words of its own, and a way forward.
	const Install::EFailure Failures[] = {
		Install::EFailure::Offline, Install::EFailure::Timeout, Install::EFailure::Http, Install::EFailure::NotPublished,
		Install::EFailure::Revoked, Install::EFailure::BadManifest, Install::EFailure::WrongVersion, Install::EFailure::WrongPlatform,
		Install::EFailure::FileMismatch, Install::EFailure::BlockedBySystem, Install::EFailure::DiskFull, Install::EFailure::Unwritable,
		Install::EFailure::UnsupportedPlatform,
	};
	TSet<FString> Seen;
	for (const Install::EFailure Code : Failures)
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.LastFailure = Failure(Code, Code == Install::EFailure::Http ? 503 : 0);
		const FNativeRuntimeInstallView View = FormatNativeRuntimeInstall(Facts);
		const FString Name = Install::FailureCode(Code);
		TestTrue(FString::Printf(TEXT("%s is shown as a failure with a reason"), *Name), View.Gate == ENativeRuntimeGate::Failed && !View.Detail.IsEmpty());
		const bool bFinal = Code == Install::EFailure::Revoked || Code == Install::EFailure::UnsupportedPlatform;
		TestEqual(FString::Printf(TEXT("%s offers a retry only when a retry can help"), *Name), View.PrimaryLabel.IsEmpty(), bFinal);
		TestEqual(FString::Printf(TEXT("%s points at Settings only when Settings can fix it"), *Name), View.bPointsToSettings, Code == Install::EFailure::NotPublished);
		Seen.Add(View.Detail.ToString());
	}
	// The four verification failures share one sentence on purpose.
	TestEqual(TEXT("Distinct failures read differently"), Seen.Num(), int32(UE_ARRAY_COUNT(Failures)) - 3);
	{
		FNativeRuntimeInstallFacts Facts = Missing();
		Facts.LastFailure = Failure(Install::EFailure::Http, 503);
		TestTrue(TEXT("An HTTP failure names the status"), FormatNativeRuntimeInstall(Facts).Detail.ToString().Contains(TEXT("503")));
		Facts.LastFailure = Failure(Install::EFailure::NotPublished, 404);
		TestTrue(TEXT("An unpublished version is named, so a developer knows why"), FormatNativeRuntimeInstall(Facts).Detail.ToString().Contains(TEXT("4.1.0")));
		Facts.LastFailure = Failure(Install::EFailure::Cancelled);
		TestTrue(TEXT("A cancel the user asked for is not an error: the offer returns"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Offer);
		Facts.LastFailure = Failure(Install::EFailure::Cancelled, 0, TEXT("worker_unavailable"));
		TestTrue(TEXT("An install that never started says so"), FormatNativeRuntimeInstall(Facts).Gate == ENativeRuntimeGate::Failed);
	}
	{
		// What opens the chat page without a download.
		TestTrue(TEXT("Both executables resolving opens it"), NativeRuntimeResolves(false, true, true));
		TestFalse(TEXT("A bundle that lost its bridge does not: the install step repairs it"), NativeRuntimeResolves(false, true, false));
		TestFalse(TEXT("Nor one that lost its host"), NativeRuntimeResolves(false, false, true));
		TestTrue(TEXT("A developer override is never walled, whatever else is missing"), NativeRuntimeResolves(true, false, false));
	}
	{
		// The agent setup page used to tell a source install to "check the
		// plugin installation"; it now names the one place that fixes it.
		FNativeAgentSetupSnapshot Row;
		Row.Family = ENativeAgentSetupFamily::Registry;
		Row.Files.RuntimeExecutable = TEXT("C:/nowhere/neostack-agent-hostd.exe");
		const FText Before = FormatNativeAgentSetup(Row, {}).Runtime;
		Row.bRuntimeNeedsInstall = true;
		const FText After = FormatNativeAgentSetup(Row, {}).Runtime;
		TestTrue(TEXT("Agent setup points a source install at the install step"), !After.EqualTo(Before) && !After.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeInstallServiceTest, "NeoStack.NativeChat.RuntimeInstall.ServiceLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeInstallServiceTest::RunTest(const FString&)
{
	using namespace NativeChatRuntimeInstallTestsPrivate;
	FNativeRuntimeInstallService& Service = FNativeRuntimeInstallService::Get();
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Owned worker pool starts"), Jobs.Start(1, 4))) return false;
	ON_SCOPE_EXIT
	{
		Service.ResetForTest();
		Jobs.Shutdown();
		// Adopt() below moved the process-wide resolver; put the real verdict back.
		Bundle::RefreshAsync();
	};
	int32 Changes = 0;
	const FDelegateHandle Handle = Service.OnChanged().AddLambda([&Changes] { ++Changes; });
	ON_SCOPE_EXIT { Service.OnChanged().Remove(Handle); };

	{
		Service.ResetForTest();
		TestTrue(TEXT("Without hooks an automation run never sees the step, whatever the machine has"), !Service.Blocks());
	}

	FSteeredWorker Worker;
	FNativeRuntimeInstallService::FTestHooks Hooks;
	Hooks.State = Bundle::EState::Missing;
	Hooks.bRuntimeResolves = false;
	Hooks.Worker = Worker.Bind();
	Hooks.Jobs = &Jobs;
	Service.ResetForTest(Hooks);
	TestTrue(TEXT("A missing runtime blocks the chat page"), Service.Blocks() && Service.Gate() == ENativeRuntimeGate::Offer);
	TestEqual(TEXT("Nothing is fetched before the user agrees"), Worker.Calls.load(), 0);

	// Cancel.
	Worker.Outcome = Failure(Install::EFailure::Offline);
	TestTrue(TEXT("Install starts"), Service.BeginInstall() && Service.Gate() == ENativeRuntimeGate::Installing);
	TestFalse(TEXT("A second install cannot start beside the first"), Service.BeginInstall());
	TestTrue(TEXT("Progress reaches the view"), PollUntil(Service, [&] { return Service.View().Fraction.IsSet(); })
		&& FMath::IsNearlyEqual(Service.View().Fraction.GetValue(), 0.25f));
	Service.CancelInstall();
	TestTrue(TEXT("A requested cancel shows at once"), Service.Gate() == ENativeRuntimeGate::Installing && !Service.View().bCanCancel);
	TestTrue(TEXT("The cancelled install returns to the offer, not to an error"),
		PollUntil(Service, [&] { return Service.Gate() == ENativeRuntimeGate::Offer; }) && Worker.bSawCancel.load());

	// Failure, then retry.
	Worker.bRelease.store(true);
	TestTrue(TEXT("Install starts again"), Service.BeginInstall());
	TestTrue(TEXT("A failure is shown with a retry"), PollUntil(Service, [&] { return Service.Gate() == ENativeRuntimeGate::Failed; }) && !Service.View().PrimaryLabel.IsEmpty());
	TestTrue(TEXT("The step still blocks after a failure"), Service.Blocks());

	// Success adopts the directory; a cancel that arrives too late changes nothing.
	const FString Directory = TEXT("C:/fixture/runtimes/neostack-plugin/4.1.0/Win64/000000000000-00000000");
	Worker.Outcome = Install::FResult();
	Worker.Outcome.Directory = Directory;
	Worker.bRelease.store(false);
	const int32 CallsBefore = Worker.Calls.load();
	TestTrue(TEXT("Retry starts"), Service.BeginInstall());
	TestTrue(TEXT("The retry runs"), PollUntil(Service, [&] { return Worker.Calls.load() == CallsBefore + 1; }));
	Service.CancelInstall();
	TestTrue(TEXT("A published install is adopted even though a cancel was pending"),
		PollUntil(Service, [&] { return Bundle::ActiveDirectory() == Directory; }));
	Hooks.State = Bundle::EState::Ready;
	Service.ResetForTest(Hooks);
	TestTrue(TEXT("With a runtime resolved the chat page is itself again"), !Service.Blocks());
	TestTrue(TEXT("Listeners were told"), Changes > 0);

	// The module stops and starts again in one process: Live Coding, or the
	// plugin disabled and enabled. Installs must still start afterwards.
	Hooks.State = Bundle::EState::Missing;
	Service.ResetForTest(Hooks);
	Service.Shutdown();
	Service.Initialize();
	Worker.Outcome = Failure(Install::EFailure::Offline);
	Worker.bRelease.store(true);
	TestTrue(TEXT("An install starts after the service was shut down and initialized again"), Service.BeginInstall());
	TestTrue(TEXT("...and runs to its result"), PollUntil(Service, [&] { return Service.Gate() == ENativeRuntimeGate::Failed; }));

	// A worker pool that is not running.
	FNativeChatBackgroundJobs Stopped;
	Hooks.State = Bundle::EState::Missing;
	Hooks.Jobs = &Stopped;
	Service.ResetForTest(Hooks);
	TestFalse(TEXT("An install that cannot start reports it"), Service.BeginInstall());
	TestTrue(TEXT("...as a failure the user can retry"), Service.Gate() == ENativeRuntimeGate::Failed && !Service.View().PrimaryLabel.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeInstallPanelTest, "NeoStack.NativeChat.RuntimeInstall.PanelFollowsTheService",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeInstallPanelTest::RunTest(const FString&)
{
	using namespace NativeChatRuntimeInstallTestsPrivate;
	FNativeRuntimeInstallService& Service = FNativeRuntimeInstallService::Get();
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Owned worker pool starts"), Jobs.Start(1, 4))) return false;
	ON_SCOPE_EXIT { Service.ResetForTest(); Jobs.Shutdown(); };

	FSteeredWorker Worker;
	Worker.Outcome = Failure(Install::EFailure::NotPublished, 404);
	FNativeRuntimeInstallService::FTestHooks Hooks;
	Hooks.State = Bundle::EState::Missing;
	Hooks.bRuntimeResolves = false;
	Hooks.Worker = Worker.Bind();
	Hooks.Jobs = &Jobs;
	Service.ResetForTest(Hooks);

	int32 SettingsOpened = 0;
	const TSharedRef<SWidget> Panel = BuildNativeRuntimeInstallPanel(FSimpleDelegate::CreateLambda([&SettingsOpened] { ++SettingsOpened; }));
	auto Button = [&](FName Tag) { return StaticCastSharedPtr<SButton>(Find(Panel, Tag)); };
	const TSharedPtr<SButton> Primary = Button("NativeChat.RuntimeInstall.Primary");
	const TSharedPtr<SButton> Cancel = Button("NativeChat.RuntimeInstall.Cancel");
	const TSharedPtr<SButton> Settings = Button("NativeChat.RuntimeInstall.Settings");
	const TSharedPtr<SWidget> Progress = Find(Panel, "NativeChat.RuntimeInstall.Progress");
	if (!TestTrue(TEXT("The step has its three actions and a progress bar"), Primary && Cancel && Settings && Progress)) return false;

	TestTrue(TEXT("The offer shows the install action and no cancel or progress"),
		Primary->GetVisibility().IsVisible() && !Cancel->GetVisibility().IsVisible() && !Progress->GetVisibility().IsVisible());
	TestTrue(TEXT("The title and body are the service's"), TextOf(Panel, "NativeChat.RuntimeInstall.Title").EqualTo(Service.View().Title)
		&& TextOf(Panel, "NativeChat.RuntimeInstall.Body").EqualTo(Service.View().Body));
	TestTrue(TEXT("Every action is reachable from the keyboard"), Primary->SupportsKeyboardFocus() && Cancel->SupportsKeyboardFocus() && Settings->SupportsKeyboardFocus());
	TestTrue(TEXT("Settings is always within reach"), Settings->GetVisibility().IsVisible());

	Settings->SimulateClick();
	TestEqual(TEXT("Open settings calls the owner"), SettingsOpened, 1);
	TestEqual(TEXT("...and fetches nothing"), Worker.Calls.load(), 0);

	Primary->SimulateClick();
	TestTrue(TEXT("Install swaps the primary action for cancel and progress"),
		Service.Gate() == ENativeRuntimeGate::Installing && !Primary->GetVisibility().IsVisible() && Cancel->GetVisibility().IsVisible() && Cancel->IsEnabled() && Progress->GetVisibility().IsVisible());
	TestTrue(TEXT("The bar fills with the download"), PollUntil(Service, [&] { return Service.View().Fraction.IsSet(); }));
	const TSharedPtr<SWidget> Meter = Progress->GetAllChildren()->Num() ? Progress->GetAllChildren()->GetChildAt(0).ToSharedPtr() : nullptr;
	TestTrue(TEXT("The meter shows the service's fraction"), Meter && NativeMeterFractionForTest(Meter.ToSharedRef()).IsSet());

	Worker.bRelease.store(true);
	TestTrue(TEXT("A failure is shown in place, with a retry"), PollUntil(Service, [&] { return Service.Gate() == ENativeRuntimeGate::Failed; })
		&& Primary->GetVisibility().IsVisible() && !Cancel->GetVisibility().IsVisible() && !Progress->GetVisibility().IsVisible()
		&& TextOf(Panel, "NativeChat.RuntimeInstall.Detail").EqualTo(Service.View().Detail) && !Service.View().Detail.IsEmpty());
	TestTrue(TEXT("Settings stays within reach after a failure that Settings fixes"), Service.View().bPointsToSettings && Settings->GetVisibility().IsVisible());
	return true;
}

// The production pool and the production worker, with nothing to download:
// the default path constructs, settles and leaves no job behind.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRuntimeInstallProductionConstructionTest, "NeoStack.NativeChat.RuntimeInstall.ProductionConstruction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRuntimeInstallProductionConstructionTest::RunTest(const FString&)
{
	using namespace NativeChatRuntimeInstallTestsPrivate;
	FNativeRuntimeInstallService& Service = FNativeRuntimeInstallService::Get();
	ON_SCOPE_EXIT { Service.ResetForTest(); };
	auto& Jobs = GetClientSetupJobs();
	if (!TestTrue(TEXT("Production setup pool is running"), Jobs.IsRunning())) return false;
	Service.ResetForTest();
	const TSharedRef<SWidget> Panel = BuildNativeRuntimeInstallPanel(FSimpleDelegate());
	TestTrue(TEXT("The panel builds against the production service"), Find(Panel, "NativeChat.RuntimeInstall.Primary").IsValid());
	TestTrue(TEXT("With no owner for Settings the action is hidden, not dead"), !Find(Panel, "NativeChat.RuntimeInstall.Settings")->GetVisibility().IsVisible());
	TestFalse(TEXT("An open gate has nothing to start"), Service.BeginInstall());
	const double End = FPlatformTime::Seconds() + 5;
	while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(0.001f);
	TestEqual(TEXT("Production construction leaves no setup jobs"), Jobs.GetOutstandingJobs(), 0);
	return true;
}
#endif
