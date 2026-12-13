// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/Tests/RuntimeDaemonTestSupport.h"
#include "Misc/AutomationTest.h"

// The runtime client over a loopback socket to a detached daemon: token in
// the hello, daemon capabilities, requests and replies, a detach that sends
// no shutdown, a dropped connection reported as such, and requests held
// while a spawned daemon is still starting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeDaemonSocketClientTest, "NeoStack.Runtime.Daemon.SocketClient",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeDaemonSocketClientTest::RunTest(const FString&)
{
	using namespace NeoStackRuntimeDaemonTest;
	using FClient = FRuntimeHostClient;
	FFakeDaemon Daemon;
	Daemon.Handler = [](const FString& Method, const TSharedPtr<FJsonObject>&, const FString& RequestId) -> TSharedPtr<FJsonObject>
	{
		if (Method == TEXT("runtime.status"))
		{
			const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetNumberField(TEXT("connections"), 1);
			Result->SetNumberField(TEXT("activeTurns"), 0);
			return FFakeDaemon::Response(RequestId, true, Result);
		}
		if (Method == TEXT("fixture.hang")) return nullptr;
		return FFakeDaemon::Error(RequestId, TEXT("UNSUPPORTED_METHOD"), TEXT("fixture"));
	};
	if (!TestTrue(TEXT("Fake daemon listens"), Daemon.Start())) return false;

	// Hello with the token, daemon capabilities, one request round trip.
	{
		const auto Client = MakeShared<FClient, ESPMode::ThreadSafe>();
		FString Error;
		TestTrue(TEXT("ConnectDaemon admits the hello"), Client->ConnectDaemon(Daemon.Endpoint(), TEXT("test-client"), &Error));
		TestTrue(TEXT("Ready after the daemon hello"), WaitUntil([&] { return Client->IsReady(); }, 5.0, [&] { Client->PumpFrames(); }));
		TestTrue(TEXT("Daemon mode"), Client->IsDaemonMode());
		TestTrue(TEXT("Attach capability parsed"), Client->SupportsAttach());
		TestTrue(TEXT("Daemon capability parsed"), Client->SupportsDaemon());
		TestEqual(TEXT("Runtime identity parsed"), Client->GetRuntimeVersion(), Daemon.RuntimeVersion);
		const TArray<TSharedPtr<FJsonObject>> Hellos = Daemon.Hellos();
		if (TestEqual(TEXT("One hello"), Hellos.Num(), 1))
		{
			TestEqual(TEXT("Hello carries the token"), Hellos[0]->GetStringField(TEXT("token")), Daemon.Token);
			TestEqual(TEXT("Hello names the client"), Hellos[0]->GetStringField(TEXT("clientVersion")), FString(TEXT("test-client")));
		}
		bool bAnswered = false, bOkReply = false;
		Client->SendRequest(TEXT("runtime.status"), MakeShared<FJsonObject>(), [&](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			bAnswered = true;
			bOkReply = bOk && Payload.IsValid() && Payload->GetNumberField(TEXT("connections")) == 1;
		});
		TestTrue(TEXT("Request answered"), WaitUntil([&] { return bAnswered; }, 5.0, [&] { Client->PumpFrames(); }));
		TestTrue(TEXT("Reply routed to the callback"), bOkReply);
		// Detach: the daemon keeps running, so no shutdown request leaves.
		Client->Disconnect(FClient::EDisconnectMode::Detach);
		TestEqual(TEXT("Detach sends no runtime.shutdown"), Daemon.Requests(TEXT("runtime.shutdown")).Num(), 0);
		TestTrue(TEXT("Socket closed"), WaitUntil([&] { return Daemon.Connected.load() == 0; }));
	}

	// The daemon drops the connection: a distinct loss reason, and pending work fails.
	{
		const auto Client = MakeShared<FClient, ESPMode::ThreadSafe>();
		FString Error;
		TestTrue(TEXT("Second connect"), Client->ConnectDaemon(Daemon.Endpoint(), TEXT("test-client"), &Error));
		TestTrue(TEXT("Ready"), WaitUntil([&] { return Client->IsReady(); }, 5.0, [&] { Client->PumpFrames(); }));
		FString LossReason, PendingCode;
		Client->OnDisconnected.AddLambda([&](const FString& Reason) { LossReason = Reason; });
		Client->SendRequest(TEXT("fixture.hang"), MakeShared<FJsonObject>(), [&](bool, TSharedPtr<FJsonObject> Payload)
		{
			if (Payload.IsValid()) Payload->TryGetStringField(TEXT("code"), PendingCode);
		});
		TestTrue(TEXT("Hanging request reached the daemon"), WaitUntil([&] { return Daemon.Requests(TEXT("fixture.hang")).Num() == 1; }));
		AddExpectedError(TEXT("The agent runtime connection closed"), EAutomationExpectedErrorFlags::Contains, 1);
		Daemon.CloseClient();
		TestTrue(TEXT("Loss reported"), WaitUntil([&] { return !LossReason.IsEmpty(); }, 5.0, [&] { Client->PumpFrames(); }));
		TestEqual(TEXT("A closed socket is reported as such"), LossReason, FString(TEXT("socket-closed")));
		TestEqual(TEXT("Pending request failed on loss"), PendingCode, FString(TEXT("SIDECAR_EXITED")));
		Client->OnDisconnected.Clear();
		Client->Disconnect(FClient::EDisconnectMode::Detach);
	}

	// Requests sent while a spawned daemon is still starting are held, then replayed.
	{
		const auto Client = MakeShared<FClient, ESPMode::ThreadSafe>();
		std::atomic<bool> bPublished{false};
		TestTrue(TEXT("Wait begins"), Client->BeginDaemonWait(
			[&](FClient::FDaemonEndpoint& Out) { if (!bPublished.load()) return false; Out = Daemon.Endpoint(); return true; },
			[] { return true; }, 10.0, TEXT("test-client")));
		TestEqual(TEXT("Connecting while waiting"), static_cast<int32>(Client->GetState()), static_cast<int32>(FClient::EState::Connecting));
		bool bAnswered = false, bOkReply = false;
		TestTrue(TEXT("A request is admitted during the wait"), Client->SendRequest(TEXT("runtime.status"), MakeShared<FJsonObject>(),
			[&](bool bOk, TSharedPtr<FJsonObject>) { bAnswered = true; bOkReply = bOk; }));
		for (int32 Pass = 0; Pass < 4; ++Pass) { PumpGameThread(0.3f); Client->PumpFrames(); }
		TestFalse(TEXT("Held, not answered, before the daemon exists"), bAnswered);
		TestEqual(TEXT("Nothing reached the daemon yet"), Daemon.Requests(TEXT("runtime.status")).Num(), 1);
		bPublished = true;
		TestTrue(TEXT("Replayed once connected"), WaitUntil([&] { return bAnswered; }, 10.0, [&] { PumpGameThread(0.3f); Client->PumpFrames(); }));
		TestTrue(TEXT("Replayed request succeeded"), bOkReply);
		TestTrue(TEXT("Ready after the wait"), Client->IsReady());
		Client->Disconnect(FClient::EDisconnectMode::Detach);
	}

	// A spawn that exits without ever listening ends the wait with a clear loss.
	{
		const auto Client = MakeShared<FClient, ESPMode::ThreadSafe>();
		FString LossReason, DeferredCode;
		Client->OnDisconnected.AddLambda([&](const FString& Reason) { LossReason = Reason; });
		AddExpectedError(TEXT("exited before it started listening"), EAutomationExpectedErrorFlags::Contains, 1);
		TestTrue(TEXT("Wait begins"), Client->BeginDaemonWait(
			[](FClient::FDaemonEndpoint&) { return false; }, [] { return false; }, 10.0, TEXT("test-client")));
		Client->SendRequest(TEXT("runtime.status"), MakeShared<FJsonObject>(), [&](bool, TSharedPtr<FJsonObject> Payload)
		{
			if (Payload.IsValid()) Payload->TryGetStringField(TEXT("code"), DeferredCode);
		});
		TestTrue(TEXT("Wait failed"), WaitUntil([&] { return !LossReason.IsEmpty(); }, 5.0, [&] { PumpGameThread(0.3f); }));
		TestEqual(TEXT("Loss reason"), LossReason, FString(TEXT("daemon-unavailable")));
		TestEqual(TEXT("Held request failed with the daemon code"), DeferredCode, FString(TEXT("DAEMON_UNAVAILABLE")));
		Client->OnDisconnected.Clear();
		Client->Disconnect(FClient::EDisconnectMode::Detach);
	}
	Daemon.Shutdown();
	return true;
}
#endif
