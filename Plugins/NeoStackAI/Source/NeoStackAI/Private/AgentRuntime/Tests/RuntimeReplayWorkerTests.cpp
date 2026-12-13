// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AgentRuntime/ReplayProjectionWorker.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Chat/ChatStore.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include <atomic>

namespace
{
struct FReplayWorkerProbe
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	TUniquePtr<FReplayProjectionCancellation> Cancellation; // published before Entered
	std::atomic<bool> Returned{false}, ObservedStop{false}, ObservedBlocked{false}, GateTimedOut{false};
	std::atomic<int32> Destroyed{0}, DestroyedOnGT{0}, Bodies{0};
};

struct FReplayCapture
{
	TSharedRef<FReplayWorkerProbe, ESPMode::ThreadSafe> Probe;
	bool bGateDestructor;
	// Representative owned transcript payload; no Slate objects or provider.
	FString Snapshot = FString::ChrN(256 * 1024, TEXT('x'));
	FReplayCapture(TSharedRef<FReplayWorkerProbe, ESPMode::ThreadSafe> InProbe, bool bInGate)
		: Probe(MoveTemp(InProbe)), bGateDestructor(bInGate) {}
	~FReplayCapture()
	{
		if (bGateDestructor)
		{
			Probe->Entered->Trigger();
			if (!Probe->Release->Wait(5000)) Probe->GateTimedOut.store(true);
		}
		Snapshot.Reset();
		if (IsInGameThread()) Probe->DestroyedOnGT.fetch_add(1);
		Probe->Destroyed.fetch_add(1);
	}
};

// A fixture-owned, joined thread releases the gate only after cancellation is
// visible. It never dereferences the worker/bridge, even if the barrier is wrong.
class FReplayReleaseThread final : public FRunnable
{
public:
	explicit FReplayReleaseThread(TSharedRef<FReplayWorkerProbe, ESPMode::ThreadSafe> InProbe)
		: Probe(MoveTemp(InProbe)) {}
	uint32 Run() override
	{
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (!Probe->Cancellation->IsCancelled() && FPlatformTime::Seconds() < Deadline)
			FPlatformProcess::SleepNoStats(0.001f);
		Probe->ObservedStop.store(Probe->Cancellation->IsCancelled());
		Probe->ObservedBlocked.store(!Probe->Returned.load() && Probe->Destroyed.load() == 0);
		Probe->Release->Trigger();
		return 0;
	}
private:
	TSharedRef<FReplayWorkerProbe, ESPMode::ThreadSafe> Probe;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReplayWorkerShutdownTest, "NeoStack.Runtime.ReplayWorker.Shutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeReplayWorkerShutdownTest::RunTest(const FString&)
{
	FRuntimeHostSessionBridge Bridge;
	const auto Probe = MakeShared<FReplayWorkerProbe, ESPMode::ThreadSafe>();
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Bridge.Shutdown(); };
	Bridge.ReplayProjectionWorker = MakeUnique<FReplayProjectionWorker>(1);
	auto Job = MakeUnique<FRuntimeHostSessionBridge::FReplayProjectionJob>();
	Job->SessionId = TEXT("isolated-worker-retirement"); Job->Generation = 1;
	Job->Future = Bridge.ReplayProjectionWorker->TrySubmit<FRuntimeHostSessionBridge::FReplayProjectionResult>(Allowed, [&]
	{
		return [Capture = MakeUnique<FReplayCapture>(Probe, true)](const FReplayProjectionCancellation& Cancel)
		{
			Capture->Probe->Cancellation = MakeUnique<FReplayProjectionCancellation>(Cancel);
			FRuntimeHostSessionBridge::FReplayProjectionResult Result; Result.bSucceeded = true; return Result;
		};
	});
	if (!TestTrue(TEXT("Owned replay lane admits work"), Job->Future.IsValid())) return false;
	if (!TestTrue(TEXT("Callable reaches finite destructor gate"), Probe->Entered->Wait(5000))) return false;
	TestTrue(TEXT("Result is ready while callable destructor is still blocked"), Job->Future.IsReady());
	TestEqual(TEXT("Payload destruction is still outstanding"), Bridge.ReplayProjectionWorker->GetOutstandingJobs(), 1);
	Bridge.ReplayProjectionJobs.Add(MoveTemp(Job));
	// Real ticker consumes an obsolete result. The barrier must still join its
	// worker even though no result futures remain in the bridge's job collection.
	TestFalse(TEXT("Consuming stale result removes idle polling"), Bridge.TickReplayProjection(0));
	TestTrue(TEXT("Result collection is empty before shutdown"), Bridge.ReplayProjectionJobs.IsEmpty());
	TestEqual(TEXT("Consumed future does not imply capture retirement"), Probe->Destroyed.load(), 0);
	FReplayReleaseThread Releaser(Probe);
	TUniquePtr<FRunnableThread> ReleaseThread(FRunnableThread::Create(&Releaser, TEXT("ReplayShutdownFixture")));
	if (!TestTrue(TEXT("Controlled release thread starts"), ReleaseThread.IsValid())) return false;
	Bridge.Shutdown(); Probe->Returned.store(true);
	ReleaseThread->WaitForCompletion(); ReleaseThread.Reset();
	TestTrue(TEXT("Shutdown cancellation reaches the owned worker"), Probe->ObservedStop.load());
	TestTrue(TEXT("Shutdown has not returned while destructor is gated"), Probe->ObservedBlocked.load());
	TestFalse(TEXT("Destructor gate did not escape by timeout"), Probe->GateTimedOut.load());
	TestEqual(TEXT("Shutdown joins complete snapshot destruction"), Probe->Destroyed.load(), 1);
	TestEqual(TEXT("Snapshot destruction stays off GT"), Probe->DestroyedOnGT.load(), 0);
	TestFalse(TEXT("Bridge releases its joined worker"), Bridge.ReplayProjectionWorker.IsValid());
	TestFalse(TEXT("Shutdown leaves no projection ticker"), Bridge.ReplayProjectionTicker.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReplayWorkerAdmissionTest, "NeoStack.Runtime.ReplayWorker.AdmissionAndCancellation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeReplayWorkerAdmissionTest::RunTest(const FString&)
{
	FReplayProjectionWorker Worker(3);
	const auto Probe = MakeShared<FReplayWorkerProbe, ESPMode::ThreadSafe>();
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	const auto CancelledOwner = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	int32 Factories = 0;
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Worker.Shutdown(); };
	auto Running = Worker.TrySubmit<int32>(Allowed, [&]
	{
		++Factories;
		return [Capture = MakeUnique<FReplayCapture>(Probe, false)](const FReplayProjectionCancellation& Cancel)
		{
			Capture->Probe->Cancellation = MakeUnique<FReplayProjectionCancellation>(Cancel);
			Capture->Probe->Entered->Trigger();
			if (!Capture->Probe->Release->Wait(5000)) Capture->Probe->GateTimedOut.store(true);
			return 7;
		};
	});
	if (!TestTrue(TEXT("Running fixture admitted"), Running.IsValid())) return false;
	if (!TestTrue(TEXT("Worker body reaches finite gate"), Probe->Entered->Wait(5000))) return false;
	const auto MakeQueued = [&]
	{
		++Factories;
		return [Capture = MakeUnique<FReplayCapture>(Probe, false)](const FReplayProjectionCancellation&)
		{ Capture->Probe->Bodies.fetch_add(1); return 9; };
	};
	auto Cancelled = Worker.TrySubmit<int32>(CancelledOwner, MakeQueued);
	auto Stopped = Worker.TrySubmit<int32>(Allowed, MakeQueued);
	TestTrue(TEXT("Two more jobs fit the fixed lane capacity"), Cancelled.IsValid() && Stopped.IsValid());
	auto Rejected = Worker.TrySubmit<int32>(Allowed, MakeQueued);
	TestFalse(TEXT("Saturated lane rejects gracefully"), Rejected.IsValid());
	TestEqual(TEXT("Rejected admission never copies/owns the snapshot"), Factories, 3);
	TestEqual(TEXT("Outstanding count is bounded including running work"), Worker.GetOutstandingJobs(), 3);
	CancelledOwner->Store(false);
	FReplayReleaseThread Releaser(Probe);
	TUniquePtr<FRunnableThread> ReleaseThread(FRunnableThread::Create(&Releaser, TEXT("ReplayCancellationFixture")));
	if (!TestTrue(TEXT("Controlled cancellation release starts"), ReleaseThread.IsValid())) return false;
	Worker.Shutdown(); Probe->Returned.store(true);
	ReleaseThread->WaitForCompletion(); ReleaseThread.Reset();
	TestTrue(TEXT("Service shutdown is observable by running work"), Probe->ObservedStop.load());
	TestTrue(TEXT("Shutdown stays blocked until running work is released"), Probe->ObservedBlocked.load());
	TestFalse(TEXT("Running gate did not escape by timeout"), Probe->GateTimedOut.load());
	TestTrue(TEXT("All accepted futures complete during shutdown"), Running.IsReady() && Cancelled.IsReady() && Stopped.IsReady());
	if (Running.IsReady()) TestEqual(TEXT("Cancelled running result is not published as success"), Running.Consume(), 0);
	if (Cancelled.IsReady()) TestEqual(TEXT("Owner-cancelled queued work resolves failure"), Cancelled.Consume(), 0);
	if (Stopped.IsReady()) TestEqual(TEXT("Service-cancelled queued work resolves failure"), Stopped.Consume(), 0);
	TestEqual(TEXT("Cancelled queued bodies are never invoked"), Probe->Bodies.load(), 0);
	TestEqual(TEXT("All accepted captures are destroyed by the barrier"), Probe->Destroyed.load(), 3);
	TestEqual(TEXT("Queued cancellation does not retire payloads on GT"), Probe->DestroyedOnGT.load(), 0);
	TestEqual(TEXT("No work survives joined shutdown"), Worker.GetOutstandingJobs(), 0);
	auto AfterStop = Worker.TrySubmit<int32>(Allowed, MakeQueued);
	TestFalse(TEXT("Stopped lane rejects late submissions"), AfterStop.IsValid());
	TestEqual(TEXT("Late rejection does not construct a callable"), Factories, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeReplayWorkerStoreTest, "NeoStack.Runtime.ReplayWorker.StoreBarrier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeReplayWorkerStoreTest::RunTest(const FString&)
{
	FNeoStackChatStore Store;
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated SQLite fixture"), Store.Database->Open(TEXT(":memory:")))) return false;
	Store.bInitialized = true;
	FReplayProjectionWorker Worker(2);
	const auto Probe = MakeShared<FReplayWorkerProbe, ESPMode::ThreadSafe>();
	ON_SCOPE_EXIT { Probe->Release->Trigger(); Worker.Shutdown(); Store.Shutdown(); };
	if (!TestTrue(TEXT("Create real production schema"), Store.CreateSchema())) return false;
	const auto Allowed = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
	FACPSessionMetadata Metadata;
	Metadata.SessionId = TEXT("replay-worker-store-fixture"); Metadata.AgentName = TEXT("isolated");
	Metadata.Title = TEXT("Original title"); Metadata.MessageCount = 2;
	TArray<FACPChatMessage> Completed;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FACPChatMessage Message; Message.Role = Index ? EACPMessageRole::Assistant : EACPMessageRole::User;
		FACPContentBlock Text; Text.Text = FString::Printf(TEXT("complete-%d"), Index);
		Message.ContentBlocks.Add(MoveTemp(Text)); Completed.Add(MoveTemp(Message));
	}
	auto Saved = Worker.TrySubmit<bool>(Allowed, [&]
	{
		return [&Store, Metadata, Snapshot = Completed](const FReplayProjectionCancellation& Cancel) mutable
		{ return Store.ReconcileReplayProjection(Metadata, Snapshot, [Cancel] { return !Cancel.IsCancelled(); }); };
	});
	if (!TestTrue(TEXT("Actual store job admitted"), Saved.IsValid())) return false;
	if (!TestTrue(TEXT("Actual store job completes"), Saved.WaitFor(FTimespan::FromSeconds(5)))) return false;
	TestTrue(TEXT("Worker publishes the canonical completed projection"), Saved.Consume());
	TArray<FACPChatMessage> Loaded;
	TestTrue(TEXT("Completed projection is readable"), Store.LoadMessages(Metadata.SessionId, Loaded));
	TestEqual(TEXT("Completed row count is preserved"), Loaded.Num(), 2);
	// Wait for capture retirement before admitting the next controlled two jobs.
	const double Deadline = FPlatformTime::Seconds() + 5;
	while (Worker.GetOutstandingJobs() && FPlatformTime::Seconds() < Deadline) FPlatformProcess::SleepNoStats(0.001f);
	if (!TestEqual(TEXT("Successful job retires before next phase"), Worker.GetOutstandingJobs(), 0)) return false;
	FACPSessionMetadata Renamed = Metadata; Renamed.Title = TEXT("User title"); Renamed.bHasCustomTitle = true;
	TestTrue(TEXT("Persist newer custom title"), Store.RenameStoredSession(Renamed, Renamed.Title));
	FACPChatMessage Partial = Completed.Last(); Partial.bIsStreaming = true; Partial.ContentBlocks[0].Text = TEXT("durable partial");
	TestTrue(TEXT("Seed an interrupted tail that would require replay repair"), Store.SaveMessage(Metadata.SessionId, 1, Partial));
	auto Pending = Worker.TrySubmit<bool>(Allowed, [&]
	{
		return [&Store, Metadata, Snapshot = Completed, Capture = MakeUnique<FReplayCapture>(Probe, false)]
			(const FReplayProjectionCancellation& Cancel) mutable
		{
			Capture->Probe->Cancellation = MakeUnique<FReplayProjectionCancellation>(Cancel);
			Capture->Probe->Entered->Trigger();
			if (!Capture->Probe->Release->Wait(5000)) Capture->Probe->GateTimedOut.store(true);
			return Store.ReconcileReplayProjection(Metadata, Snapshot, [Cancel] { return !Cancel.IsCancelled(); });
		};
	});
	if (!TestTrue(TEXT("Controlled actual store repair admitted"), Pending.IsValid())) return false;
	if (!TestTrue(TEXT("Repair reaches pre-store gate"), Probe->Entered->Wait(5000))) return false;
	int32 Factories = 0;
	const auto MakeStoreJob = [&]
	{
		++Factories;
		return [&Store, Metadata, Snapshot = Completed, Capture = MakeUnique<FReplayCapture>(Probe, false)]
			(const FReplayProjectionCancellation& Cancel) mutable
		{
			Capture->Probe->Bodies.fetch_add(1);
			return Store.ReconcileReplayProjection(Metadata, Snapshot, [Cancel] { return !Cancel.IsCancelled(); });
		};
	};
	auto Queued = Worker.TrySubmit<bool>(Allowed, MakeStoreJob);
	auto Saturated = Worker.TrySubmit<bool>(Allowed, MakeStoreJob);
	TestTrue(TEXT("One store job queues behind active repair"), Queued.IsValid());
	TestFalse(TEXT("Saturated store job rejected before owning a snapshot"), Saturated.IsValid());
	TestEqual(TEXT("Only accepted store factory runs"), Factories, 1);
	FReplayReleaseThread Releaser(Probe);
	TUniquePtr<FRunnableThread> ReleaseThread(FRunnableThread::Create(&Releaser, TEXT("ReplayStoreFixture")));
	if (!TestTrue(TEXT("Store fixture controller starts"), ReleaseThread.IsValid())) return false;
	Worker.Shutdown(); Probe->Returned.store(true);
	ReleaseThread->WaitForCompletion(); ReleaseThread.Reset();
	TestTrue(TEXT("Running database repair observes shutdown"), Probe->ObservedStop.load());
	TestTrue(TEXT("Barrier waits for the pending store repair"), Probe->ObservedBlocked.load());
	TestFalse(TEXT("Store gate releases before timeout"), Probe->GateTimedOut.load());
	TestTrue(TEXT("Both admitted store futures resolve before closing SQLite"), Pending.IsReady() && Queued.IsReady());
	if (Pending.IsReady()) TestFalse(TEXT("In-flight cancelled repair cannot report success"), Pending.Consume());
	if (Queued.IsReady()) TestFalse(TEXT("Queued cancelled repair cannot report success"), Queued.Consume());
	TestEqual(TEXT("Queued SQLite body was not invoked"), Probe->Bodies.load(), 0);
	TestEqual(TEXT("All database-borrowing captures retired"), Probe->Destroyed.load(), 2);
	TestEqual(TEXT("Database-borrowing payloads retire off GT"), Probe->DestroyedOnGT.load(), 0);
	Loaded.Reset(); Store.LoadMessages(Metadata.SessionId, Loaded);
	if (TestEqual(TEXT("Cancelled repair preserves durable row count"), Loaded.Num(), 2))
		TestEqual(TEXT("Cancelled repair preserves the interrupted durable tail"), Loaded[1].ContentBlocks[0].Text, FString(TEXT("durable partial")));
	FACPSessionMetadata FinalMetadata;
	TestTrue(TEXT("Metadata remains readable after cancellation"), Store.LoadSession(Metadata.SessionId, FinalMetadata));
	TestEqual(TEXT("Cancelled old snapshot preserves current custom title"), FinalMetadata.Title, Renamed.Title);
	Store.Shutdown();
	TestFalse(TEXT("SQLite is closed after the owned worker barrier"), Store.Database.IsValid());
	auto Late = Worker.TrySubmit<bool>(Allowed, MakeStoreJob);
	TestFalse(TEXT("Late submission cannot touch the closed database"), Late.IsValid());
	TestEqual(TEXT("Late submission never captures the closed store"), Factories, 1);
	TestFalse(TEXT("No late job reopens SQLite"), Store.Database.IsValid());
	return true;
}
#endif
