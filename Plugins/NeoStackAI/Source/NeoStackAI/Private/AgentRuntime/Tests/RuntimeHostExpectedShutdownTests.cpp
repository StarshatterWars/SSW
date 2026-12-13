// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "Async/Async.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeHostExpectedShutdownTest, "NeoStack.Runtime.ExpectedShutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRuntimeHostExpectedShutdownTest::RunTest(const FString&)
{
	using namespace NeoStackRuntimeWriterTest;
	using FClient = FRuntimeHostClient;
	// Exercise actual Disconnect publication and the actual writer, without a
	// child process. The pending callback runs before Disconnect joins workers.
	const auto Client = MakeShared<FClient, ESPMode::ThreadSafe>();
	void* Read = nullptr;
	if (!TestTrue(TEXT("Owned shutdown input pipe"), FRuntimeHostWriter::CreateInputPipe(Read, Client->StdinWritePipe) && Client->StartWriter()))
	{ Client->CleanupProcess(); FPlatformProcess::ClosePipe(Read, nullptr); return false; }
	Client->State = FClient::EState::Ready;
	int32 PendingFailures = 0, Disconnects = 0;
	Client->OnDisconnected.AddLambda([&](const FString& Reason)
	{ ++Disconnects; TestEqual(TEXT("Intentional close retains its one ordinary notification"), Reason, FString(TEXT("disconnected"))); });
	TestTrue(TEXT("A real pending request owns the shutdown callback seam"), Client->SendRequest(TEXT("fixture.before-shutdown"), {},
		[&](bool bOk, TSharedPtr<FJsonObject> Error)
		{
			++PendingFailures;
			TestTrue(TEXT("Pending request fails exactly once on GT during owned disconnect"), !bOk && IsInGameThread()
				&& Client->bDisconnecting && Error->GetStringField(TEXT("code")) == TEXT("DISCONNECTED"));
			TSharedPtr<FJsonObject> Request;
			const FString Wire = ReadAdmitted(*Client->Writer, Read).TrimStartAndEnd();
			if (!TestTrue(TEXT("Disconnect wrote a complete real shutdown request"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Wire), Request) && Request)) return;
			TestEqual(TEXT("Actual shutdown method"), Request->GetStringField(TEXT("method")), FString(TEXT("runtime.shutdown")));
			const FString RequestId = Request->GetStringField(TEXT("requestId"));
			const bool bAcknowledged = Async(EAsyncExecution::Thread, [Client, RequestId]
			{
				const auto Response = MakeShared<FJsonObject>();
				Response->SetStringField(TEXT("t"), TEXT("response")); Response->SetStringField(TEXT("requestId"), RequestId);
				Response->SetBoolField(TEXT("ok"), true);
				Client->ObserveReaderShutdownResponse(Response);
				Client->HandleReaderProcessExit();
				return Client->AcknowledgedShutdownRequestNumber.load(std::memory_order_acquire) != 0;
			}).Get();
			TestTrue(TEXT("Reader observes the published exact shutdown identity across threads"), bAcknowledged);
			TestEqual(TEXT("Acknowledged intentional exit queues no unexpected terminal error before cleanup"), Client->GetPendingFrameCount(), 0);
		}));
	TestTrue(TEXT("Only the fixture request was sent before Disconnect"), ReadAdmitted(*Client->Writer, Read).Contains(TEXT("fixture.before-shutdown")));
	Client->Disconnect();
	TestEqual(TEXT("One pending shutdown failure"), PendingFailures, 1);
	TestEqual(TEXT("One ordinary disconnected notification"), Disconnects, 1);
	Client->OnDisconnected.Clear(); FPlatformProcess::ClosePipe(Read, nullptr); Read = nullptr;
	// Connect calls this only after CleanupProcess has joined the old reader.
	Client->ResetShutdownObservation();
	TestTrue(TEXT("A new connection cannot inherit an acknowledgement"), Client->ShutdownRequestNumber.load() == 0 && Client->AcknowledgedShutdownRequestNumber.load() == 0);

	// These are deliberate negative fixtures. Their exact warning/error remain
	// expected once each; arbitrary log suppression would fail the test.
	for (int32 Case = 0; Case < 8; ++Case)
	{
		const auto Unexpected = MakeShared<FClient, ESPMode::ThreadSafe>();
		Unexpected->State = FClient::EState::Ready;
		Unexpected->ShutdownRequestNumber.store(Case == 0 ? 0 : 41, std::memory_order_release);
		if (Case == 5)
		{
			Unexpected->AcknowledgedShutdownRequestNumber.store(41);
			Unexpected->ResetShutdownObservation();
			Unexpected->ShutdownRequestNumber.store(42, std::memory_order_release);
		}
		int32 Events = 0, Failed = 0, Losses = 0;
		Unexpected->OnSessionEvent.AddLambda([&](const FString&, TSharedPtr<FJsonObject>) { ++Events; });
		Unexpected->OnDisconnected.AddLambda([&](const FString& Reason)
		{ ++Losses; TestEqual(TEXT("Unexpected exit retains the loss reason"), Reason, FString(TEXT("sidecar-exited"))); });
		FClient::FPendingRequest Pending;
		Pending.Callback = [&](bool bOk, TSharedPtr<FJsonObject> Error)
		{ ++Failed; TestTrue(TEXT("Unexpected exit still fails pending work after preceding frames on GT"), !bOk && IsInGameThread()
			&& Events == 1 && Error->GetStringField(TEXT("code")) == TEXT("SIDECAR_EXITED")); };
		Unexpected->PendingRequests.Add(TEXT("fixture-pending"), MoveTemp(Pending));
		AddExpectedError(TEXT("RuntimeHostClient: sidecar process exited"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedError(TEXT("RuntimeHostClient: The runtime host sidecar exited unexpectedly"), EAutomationExpectedErrorFlags::Contains, 1);
		Async(EAsyncExecution::Thread, [Unexpected, Case]
		{
			const auto Event = MakeShared<FJsonObject>(); Event->SetStringField(TEXT("t"), TEXT("event"));
			Event->SetStringField(TEXT("sessionId"), TEXT("owned-fixture")); Event->SetObjectField(TEXT("record"), MakeShared<FJsonObject>());
			FClient::FQueuedFrame Queued; Queued.Frame = Event; Unexpected->EnqueueFrame(MoveTemp(Queued));
			if (Case != 1) // no acknowledgement
			{
				const auto Response = MakeShared<FJsonObject>();
				Response->SetStringField(TEXT("t"), Case == 4 ? TEXT("event") : TEXT("response"));
				Response->SetStringField(TEXT("requestId"), Case == 2 ? TEXT("Shutdown-41") : TEXT("shutdown-41"));
				Response->SetBoolField(TEXT("ok"), Case != 3);
				if (Case == 6) Response->SetStringField(TEXT("ok"), TEXT("true"));
				if (Case == 7) Response->SetNumberField(TEXT("ok"), 1);
				Unexpected->ObserveReaderShutdownResponse(Response);
			}
			Unexpected->HandleReaderProcessExit();
		}).Get();
		TestEqual(TEXT("Unrequested/missing/wrong-ID/failed/wrong-type/stale-connection/coerced acknowledgement keeps the terminal error"), Unexpected->GetPendingFrameCount(), 2);
		TestEqual(TEXT("Wire event and terminal condition remain ordered"), Unexpected->DrainPendingFrames(8, 1.0), 2);
		TestTrue(TEXT("Unexpected exit preserves error state, callback and notification"), Unexpected->State == FClient::EState::Error && Failed == 1 && Losses == 1);
		Unexpected->OnSessionEvent.Clear(); Unexpected->OnDisconnected.Clear(); Unexpected->Disconnect();
	}
	return true;
}
#endif
