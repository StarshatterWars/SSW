// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostBudgetedDrainTest, "NeoStack.Runtime.BudgetedDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostBudgetedDrainTest::RunTest(const FString&)
{
	TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	Client->State = FRuntimeHostClient::EState::AwaitingHello;
	TArray<int32> Seen;
	bool DisconnectDuringCallback = false;
	Client->OnSessionEvent.AddLambda([&](const FString&, TSharedPtr<FJsonObject> Record)
	{
		Seen.Add(static_cast<int32>(Record->GetNumberField(TEXT("seq"))));
		if (DisconnectDuringCallback) Client->Disconnect();
	});
	auto Enqueue = [&](int32 Seq)
	{
		auto Record = MakeShared<FJsonObject>(); Record->SetNumberField(TEXT("seq"), Seq);
		auto Frame = MakeShared<FJsonObject>();
		Frame->SetStringField(TEXT("t"), TEXT("event")); Frame->SetStringField(TEXT("sessionId"), TEXT("test"));
		Frame->SetObjectField(TEXT("record"), Record);
		FRuntimeHostClient::FQueuedFrame Queued; Queued.Frame = MoveTemp(Frame); Queued.WireBytes = 100;
		return Client->EnqueueFrame(MoveTemp(Queued));
	};
	for (int32 Index = 0; Index < 10; ++Index) TestTrue(TEXT("Frame queued"), Enqueue(Index));
	TestEqual(TEXT("Frame budget caps work without dropping the rest"), Client->DrainPendingFrames(3, 100.0), 3);
	TestEqual(TEXT("Seven frames retained for another editor frame"), Client->GetPendingFrameCount(), 7);
	TestEqual(TEXT("Time budget yields after one non-preemptible callback"), Client->DrainPendingFrames(100, 0.0), 1);
	TestEqual(TEXT("Remaining frame count survives time-budget yield"), Client->GetPendingFrameCount(), 6);
	TestEqual(TEXT("Following drain completes the remaining work"), Client->DrainPendingFrames(100, 100.0), 6);
	TestEqual(TEXT("All frames delivered exactly once"), Seen.Num(), 10);
	for (int32 Index = 0; Index < Seen.Num(); ++Index) TestEqual(TEXT("Wire order survives both budget boundaries"), Seen[Index], Index);
	TestEqual(TEXT("Queue byte accounting returns to zero"), Client->QueuedFrameBytes.load(), int64(0));
	Enqueue(10); Enqueue(11);
	DisconnectDuringCallback = true;
	TestEqual(TEXT("Disconnect inside a callback stops the current drain"), Client->DrainPendingFrames(100, 100.0), 1);
	TestEqual(TEXT("Undelivered frames are released during shutdown"), Client->GetPendingFrameCount(), 0);
	TestEqual(TEXT("No event delivered after disconnect"), Seen.Num(), 11);
	TestFalse(TEXT("Late producer cannot enqueue after shutdown"), Enqueue(12));
	TestEqual(TEXT("Disconnected drain is inert"), Client->DrainPendingFrames(100, 100.0), 0);

	// The ticker owns only a weak reference; destroying an idle client removes
	// the callback and queued payloads instead of retaining it indefinitely.
	Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	Client->State = FRuntimeHostClient::EState::AwaitingHello;
	Client->StartFrameDispatcher();
	Enqueue(1);
	TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> WeakClient = Client;
	Client.Reset();
	TestFalse(TEXT("Dispatcher does not retain a released client"), WeakClient.IsValid());
	return true;
}
#endif
