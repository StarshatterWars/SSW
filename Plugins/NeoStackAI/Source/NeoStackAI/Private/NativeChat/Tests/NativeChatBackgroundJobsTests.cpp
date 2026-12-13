// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatBackgroundJobs.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>

namespace NeoStackNativeChat
{
namespace
{
struct FJobTestGate
{
	FEventRef Started{EEventMode::ManualReset};
	FEventRef Release{EEventMode::ManualReset};
	std::atomic<bool> bTimedOut{false};
	std::atomic<bool> bRanOnGameThread{false};
	std::atomic<bool> bObservedCancellation{false};
	std::atomic<int32> QueuedBodyCalls{0};
	std::atomic<int32> DestroyedCaptures{0};
};

struct FJobCaptureProbe
{
	explicit FJobCaptureProbe(TSharedRef<FJobTestGate, ESPMode::ThreadSafe> InGate)
		: Gate(MoveTemp(InGate)) {}
	~FJobCaptureProbe() { Gate->DestroyedCaptures.fetch_add(1); }
	TSharedRef<FJobTestGate, ESPMode::ThreadSafe> Gate;
};

constexpr uint32 JobTestTimeoutMilliseconds = 5000;
const FTimespan JobTestTimeout = FTimespan::FromSeconds(5);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatBackgroundPanelCancellationTest,
	"NeoStack.NativeChat.BackgroundJobs.PanelCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatBackgroundPanelCancellationTest::RunTest(const FString& Parameters)
{
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Local history worker starts"), Jobs.Start(1, 4))) return false;
	const auto Gate = MakeShared<FJobTestGate, ESPMode::ThreadSafe>();
	auto Panel = MakeUnique<FBackgroundJobScope>();
	FString Payload = TEXT("Owned history snapshot survives the panel");
	auto Running = Jobs.Submit<FString>(*Panel,
		[Gate, Payload = MoveTemp(Payload)](const FBackgroundJobCancellation&)
		{
			Gate->bRanOnGameThread.store(IsInGameThread());
			Gate->Started->Trigger();
			if (!Gate->Release->Wait(JobTestTimeoutMilliseconds)) Gate->bTimedOut.store(true);
			// Deliberately ignore cancellation: the service's post-call gate must
			// still discard a SQLite read that finished after the panel closed.
			return Payload;
		});
	if (!TestTrue(TEXT("Running read reaches controlled gate"), Gate->Started->Wait(JobTestTimeoutMilliseconds)))
	{
		Gate->Release->Trigger();
		Jobs.Shutdown();
		return false;
	}
	auto Queued = Jobs.Submit<int32>(*Panel, [Gate](const FBackgroundJobCancellation&)
	{
		Gate->QueuedBodyCalls.fetch_add(1);
		return 12;
	});

	// This is the panel's destruction path. Its return while the running read
	// remains blocked proves cancellation does not synchronously join that read.
	Panel.Reset();
	TestFalse(TEXT("Panel destruction returns before blocked read completes"), Running.IsReady());
	TestFalse(TEXT("Panel destruction does not wait for queued work"), Queued.IsReady());

	FBackgroundJobScope NextPanel;
	auto Fresh = Jobs.Submit<FString>(NextPanel, [](const FBackgroundJobCancellation& Cancellation)
	{
		return Cancellation.IsCancelled() ? TEXT("wrong token") : TEXT("New panel remains eligible");
	});
	Gate->Release->Trigger();
	const bool bRunningReady = Running.WaitFor(JobTestTimeout);
	const bool bQueuedReady = Queued.WaitFor(JobTestTimeout);
	const bool bFreshReady = Fresh.WaitFor(JobTestTimeout);
	TestTrue(TEXT("Canceled running future completes"), bRunningReady);
	TestTrue(TEXT("Canceled queued future completes"), bQueuedReady);
	TestTrue(TEXT("Fresh panel work completes"), bFreshReady);
	if (bRunningReady) TestFalse(TEXT("Late result cannot enter a closed panel"), Running.Get().IsSet());
	if (bQueuedReady) TestFalse(TEXT("Queued result is canceled"), Queued.Get().IsSet());
	if (bFreshReady)
	{
		TestTrue(TEXT("Another panel has an independent token"), Fresh.Get().IsSet());
		if (Fresh.Get().IsSet()) TestEqual(TEXT("Fresh owned result preserved"), Fresh.Get().GetValue(), FString(TEXT("New panel remains eligible")));
	}
	Jobs.Shutdown();
	TestEqual(TEXT("Canceled queued read never accesses the store"), Gate->QueuedBodyCalls.load(), 0);
	TestFalse(TEXT("No history body ran on the game thread"), Gate->bRanOnGameThread.load());
	TestFalse(TEXT("No worker gate timed out"), Gate->bTimedOut.load());
	TestEqual(TEXT("Shutdown retires all owned jobs"), Jobs.GetOutstandingJobs(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatBackgroundGenerationTest,
	"NeoStack.NativeChat.BackgroundJobs.Generation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatBackgroundGenerationTest::RunTest(const FString& Parameters)
{
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Local generation worker starts"), Jobs.Start(1, 4))) return false;
	const auto Gate = MakeShared<FJobTestGate, ESPMode::ThreadSafe>();
	FBackgroundJobScope Scope;
	auto Previous = Jobs.Submit<int32>(Scope, [Gate](const FBackgroundJobCancellation& Cancellation)
	{
		Gate->Started->Trigger();
		if (!Gate->Release->Wait(JobTestTimeoutMilliseconds)) Gate->bTimedOut.store(true);
		Gate->bObservedCancellation.store(Cancellation.IsCancelled());
		return 1;
	});
	if (!TestTrue(TEXT("Old generation starts"), Gate->Started->Wait(JobTestTimeoutMilliseconds)))
	{
		Gate->Release->Trigger();
		Jobs.Shutdown();
		return false;
	}
	Scope.Reset();
	auto Current = Jobs.Submit<int32>(Scope, [](const FBackgroundJobCancellation& Cancellation)
	{
		return Cancellation.IsCancelled() ? -1 : 2;
	});
	Gate->Release->Trigger();
	const bool bPreviousReady = Previous.WaitFor(JobTestTimeout);
	const bool bCurrentReady = Current.WaitFor(JobTestTimeout);
	TestTrue(TEXT("Old generation resolves"), bPreviousReady);
	TestTrue(TEXT("New generation resolves"), bCurrentReady);
	if (bPreviousReady) TestFalse(TEXT("Old generation is discarded"), Previous.Get().IsSet());
	if (bCurrentReady)
	{
		TestTrue(TEXT("New generation remains eligible"), Current.Get().IsSet());
		if (Current.Get().IsSet()) TestEqual(TEXT("New generation result"), Current.Get().GetValue(), 2);
	}
	Jobs.Shutdown();
	TestTrue(TEXT("Old token retains cancellation after scope reset"), Gate->bObservedCancellation.load());
	TestFalse(TEXT("Generation gate did not time out"), Gate->bTimedOut.load());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatBackgroundShutdownTest,
	"NeoStack.NativeChat.BackgroundJobs.Shutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatBackgroundShutdownTest::RunTest(const FString& Parameters)
{
	FNativeChatBackgroundJobs Jobs;
	FBackgroundJobScope Scope;
	const auto Gate = MakeShared<FJobTestGate, ESPMode::ThreadSafe>();
	auto BeforeStart = Jobs.Submit<int32>(Scope, [Gate](const FBackgroundJobCancellation&)
	{
		Gate->QueuedBodyCalls.fetch_add(1);
		return 0;
	});
	TestTrue(TEXT("Unavailable service returns a completed future"), BeforeStart.IsReady());
	if (BeforeStart.IsReady()) TestFalse(TEXT("Unavailable service rejects work"), BeforeStart.Get().IsSet());
	if (!TestTrue(TEXT("Local shutdown worker starts"), Jobs.Start(1, 2))) return false;
	auto Running = Jobs.Submit<int32>(Scope,
		[Gate, Probe = MakeUnique<FJobCaptureProbe>(Gate)](const FBackgroundJobCancellation& Cancellation)
		{
			Gate->Started->Trigger();
			const double Deadline = FPlatformTime::Seconds() + 5.0;
			while (!Cancellation.IsCancelled() && FPlatformTime::Seconds() < Deadline)
			{
				Gate->Release->Wait(5);
			}
			Gate->bObservedCancellation.store(Cancellation.IsCancelled());
			Gate->bTimedOut.store(!Cancellation.IsCancelled());
			return 3;
		});
	if (!TestTrue(TEXT("Running job enters cancellation loop"), Gate->Started->Wait(JobTestTimeoutMilliseconds)))
	{
		Jobs.Shutdown();
		return false;
	}
	auto Queued = Jobs.Submit<int32>(Scope,
		[Gate, Probe = MakeUnique<FJobCaptureProbe>(Gate)](const FBackgroundJobCancellation&)
		{
			Gate->QueuedBodyCalls.fetch_add(1);
			return 4;
		});
	TestEqual(TEXT("Running plus queued work reaches limit"), Jobs.GetOutstandingJobs(), 2);
	auto Overflow = Jobs.Submit<int32>(Scope, [Gate](const FBackgroundJobCancellation&)
	{
		Gate->QueuedBodyCalls.fetch_add(1);
		return 5;
	});
	TestTrue(TEXT("Full queue rejects without blocking"), Overflow.IsReady());
	if (Overflow.IsReady()) TestFalse(TEXT("Overflow has no result"), Overflow.Get().IsSet());
	TestEqual(TEXT("Queue cannot grow past its configured bound"), Jobs.GetOutstandingJobs(), 2);

	Jobs.Shutdown();
	TestFalse(TEXT("Pool is unavailable after drain"), Jobs.IsRunning());
	TestTrue(TEXT("Drain completes running future"), Running.IsReady());
	TestTrue(TEXT("Drain completes abandoned queued future"), Queued.IsReady());
	if (Running.IsReady()) TestFalse(TEXT("Drain discards running result"), Running.Get().IsSet());
	if (Queued.IsReady()) TestFalse(TEXT("Drain discards queued result"), Queued.Get().IsSet());
	TestTrue(TEXT("Running job observes module cancellation"), Gate->bObservedCancellation.load());
	TestFalse(TEXT("Module drain did not depend on the timeout"), Gate->bTimedOut.load());
	TestEqual(TEXT("No rejected or abandoned body executed"), Gate->QueuedBodyCalls.load(), 0);
	TestEqual(TEXT("Drain includes running and queued callable destruction"), Gate->DestroyedCaptures.load(), 2);
	TestEqual(TEXT("No jobs remain before store shutdown"), Jobs.GetOutstandingJobs(), 0);

	auto AfterShutdown = Jobs.Submit<int32>(Scope, [Gate](const FBackgroundJobCancellation&)
	{
		Gate->QueuedBodyCalls.fetch_add(1);
		return 6;
	});
	TestTrue(TEXT("Submission after shutdown resolves immediately"), AfterShutdown.IsReady());
	if (AfterShutdown.IsReady()) TestFalse(TEXT("Stopped service does not start work"), AfterShutdown.Get().IsSet());
	Jobs.Shutdown();
	if (TestTrue(TEXT("Explicit registration can start a fresh service generation"), Jobs.Start(1, 2)))
	{
		auto Restarted = Jobs.Submit<int32>(Scope, [](const FBackgroundJobCancellation&) { return 7; });
		const bool bRestartedReady = Restarted.WaitFor(JobTestTimeout);
		TestTrue(TEXT("New service generation resolves"), bRestartedReady);
		if (bRestartedReady)
		{
			TestTrue(TEXT("Old service stop token does not cancel new jobs"), Restarted.Get().IsSet());
			if (Restarted.Get().IsSet()) TestEqual(TEXT("Restart result preserved"), Restarted.Get().GetValue(), 7);
		}
		Jobs.Shutdown();
	}
	TestEqual(TEXT("Stopped service never executes a rejected body"), Gate->QueuedBodyCalls.load(), 0);
	return true;
}
}
#endif
