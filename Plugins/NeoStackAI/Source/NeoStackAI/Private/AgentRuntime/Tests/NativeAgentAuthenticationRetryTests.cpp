// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
class FAuthRetryTickerRetirement final : public IAutomationLatentCommand
{
public:
	FAuthRetryTickerRetirement(FAutomationTestBase* InTest, TArray<FTSTicker::FDelegateHandle> InHandles)
		: Test(InTest), Handles(MoveTemp(InHandles)), Deadline(FPlatformTime::Seconds() + 2.) {}
	bool Update() override
	{
		const bool Retained = Handles.ContainsByPredicate([](const auto& Handle) { return Handle.IsValid(); });
		if (Retained && FPlatformTime::Seconds() < Deadline) return false;
		Test->TestFalse(TEXT("No retry ticker survives its isolated bridge after real engine ticks"), Retained);
		return true;
	}
private:
	FAutomationTestBase* Test;
	TArray<FTSTicker::FDelegateHandle> Handles;
	double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentAuthenticationRetryTest, "NeoStack.NativeChat.AgentAuth.SessionRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentAuthenticationRetryTest::RunTest(const FString&)
{
	TArray<FTSTicker::FDelegateHandle> RegisteredTickers;
	// No singleton client, real provider, user transcript or prompt dispatch.
	// Writer-backed pipes exercise request sequencing and real response callbacks.
	for (int32 Scenario = 0; Scenario < 11; ++Scenario)
	{
		FRuntimeHostSessionBridge Bridge;
		Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
		const auto Client = Bridge.Client; void* ReadPipe = nullptr;
		if (!TestTrue(TEXT("Isolated request pipe"), FRuntimeHostWriter::CreateInputPipe(ReadPipe, Client->StdinWritePipe) && Client->StartWriter())) return false;
		Client->State = FRuntimeHostClient::EState::Ready;
		auto& Session = Bridge.Sessions.Add(TEXT("auth-fixture"));
		Session.AgentName = TEXT("fixture-agent"); Session.LastState = EACPClientState::Error;
		Session.WorkingDirectory = TEXT("C:/Fixture/Project");
		const auto Queued = MakeShared<FJsonObject>(); Queued->SetStringField(TEXT("sessionId"), TEXT("auth-fixture"));
		Session.QueuedPrompts.Add(Queued);
		bool Current = true; int32 Completions = 0; bool Result = false; FString Error;
		FString CompletionMessage;
		auto Completed = [&](bool Ok, const FString& Message) { ++Completions; Result = Ok; CompletionMessage = Message; };
		auto Reply = [&](const FString& Id, bool Ok, const TSharedRef<FJsonObject>& Payload)
		{
			auto Frame = MakeShared<FJsonObject>(); Frame->SetStringField(TEXT("t"), TEXT("response"));
			Frame->SetStringField(TEXT("requestId"), Id); Frame->SetBoolField(TEXT("ok"), Ok);
			Frame->SetObjectField(Ok ? TEXT("result") : TEXT("error"), Payload); Client->HandleFrameOnGameThread(Frame);
		};
		auto Read = [&]() -> TSharedPtr<FJsonObject>
		{
			TSharedPtr<FJsonObject> Request;
			TestTrue(TEXT("Real admitted request decodes"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe)), Request));
			return Request;
		};
		TestFalse(TEXT("Missing method refuses before closing the chat"), Bridge.BeginAuthenticationRetry(TEXT("auth-fixture"), FString(), [&] { return Current; }, Completed, &Error));
		TestTrue(TEXT("Missing method emits no request"), Client->PendingRequests.IsEmpty());
		if (Scenario == 6)
		{
			Session.LastState = EACPClientState::Prompting;
			TestFalse(TEXT("Retry cannot interrupt an active task"), Bridge.BeginAuthenticationRetry(TEXT("auth-fixture"), TEXT("chat-gpt"), [&] { return Current; }, Completed, &Error));
			TestEqual(TEXT("Active task receives no callback"), Completions, 0);
			TestTrue(TEXT("Active task state retained"), Session.LastState == EACPClientState::Prompting);
		}
		else
		{
			TestTrue(TEXT("Failed session accepts explicit retry"), Bridge.BeginAuthenticationRetry(TEXT("auth-fixture"), TEXT("chat-gpt"), [&] { return Current; }, Completed, &Error));
			RegisteredTickers.Add(Bridge.AuthenticationRetryTicker);
			const auto Close = Read();
			TestTrue(TEXT("First request only closes exact session"), Close && Close->GetStringField(TEXT("method")) == TEXT("session.close") && Close->GetObjectField(TEXT("params"))->GetStringField(TEXT("sessionId")) == TEXT("auth-fixture"));
			TestEqual(TEXT("Held close is not restart completion"), Completions, 0);
			TestTrue(TEXT("Queued user prompt remains owned without dispatch"), Session.QueuedPrompts.Num() == 1 && Session.QueuedPrompts[0] == Queued);
			TestFalse(TEXT("Second retry cannot overlap held close"), Bridge.BeginAuthenticationRetry(TEXT("auth-fixture"), TEXT("chat-gpt"), [&] { return Current; }, Completed, &Error));
			if (Scenario == 1) Current = false;
			if (Scenario == 2) Bridge.Sessions.Add(TEXT("auth-fixture"), FRuntimeHostSessionBridge::FBridgeSession());
			if (Scenario == 3) Client->State = FRuntimeHostClient::EState::Disconnected;
			if (Scenario == 4) Bridge.NoteSavedAgentConfiguration(TEXT("changed-after-close"));
			auto Terminal = MakeShared<FJsonObject>(); Terminal->SetStringField(TEXT("runtimeState"), TEXT("closed")); Terminal->SetStringField(TEXT("turnState"), TEXT("idle"));
			if (Scenario == 8)
			{
				Bridge.HandleSessionState(TEXT("auth-fixture"), Terminal);
				Bridge.TickAuthenticationRetries(0);
				TestEqual(TEXT("Early terminal never bypasses held close acknowledgement"), Client->PendingRequests.Num(), 1);
			}
			auto Ack = MakeShared<FJsonObject>(); Ack->SetBoolField(TEXT("closed"), true);
			if (Scenario == 5) { Ack->SetStringField(TEXT("message"), TEXT("Synthetic close timeout")); }
			Reply(Close->GetStringField(TEXT("requestId")), Scenario != 5, Ack);
			if (Scenario == 0 || Scenario == 7 || Scenario == 8 || Scenario == 10)
			{
				if (Scenario != 8)
				{
					Bridge.TickAuthenticationRetries(0);
					TestTrue(TEXT("Close acknowledgement alone never reopens"), Client->PendingRequests.IsEmpty());
					Bridge.HandleSessionState(TEXT("auth-fixture"), Terminal);
				}
				Bridge.TickAuthenticationRetries(0);
				auto Start = Read();
				if (Scenario == 10)
				{
					auto StillRunning = MakeShared<FJsonObject>(); StillRunning->SetStringField(TEXT("code"), TEXT("SESSION_ALREADY_OPEN"));
					Reply(Start->GetStringField(TEXT("requestId")), false, StillRunning);
					TestEqual(TEXT("Terminal projection before worker exit is not reported as failure"), Completions, 0);
					TestFalse(TEXT("Worker settlement clears request pending state"), Bridge.Sessions.FindChecked(TEXT("auth-fixture")).AuthenticationRetryOwner->bStartPending);
					Bridge.Sessions.FindChecked(TEXT("auth-fixture")).AuthenticationRetryOwner->NextAttempt = 0;
					Bridge.TickAuthenticationRetries(0); Start = Read();
				}
				TestTrue(TEXT("Acknowledged close precedes restart"), Start && Start->GetStringField(TEXT("method")) == TEXT("session.resume_authenticated"));
				const auto Params = Start->GetObjectField(TEXT("params"));
				TestEqual(TEXT("Retry preserves the explicitly chosen account method"), Params->GetStringField(TEXT("requestedAuthMethod")), FString(TEXT("chat-gpt")));
				TestEqual(TEXT("Restart resumes the same session even without native ID"), Params->GetStringField(TEXT("resumeSessionId")), FString(TEXT("auth-fixture")));
				TestEqual(TEXT("Restart preserves project directory"), Params->GetStringField(TEXT("cwd")), FString(TEXT("C:/Fixture/Project")));
				TestFalse(TEXT("Restart contains no synthetic prompt"), Params->HasField(TEXT("prompt")));
				TestEqual(TEXT("Start admission is not completion"), Completions, 0);
				auto Started = MakeShared<FJsonObject>(); Started->SetBoolField(TEXT("accepted"), true);
				if (Scenario == 7) Started->SetStringField(TEXT("code"), TEXT("UNSUPPORTED_METHOD"));
				Reply(Start->GetStringField(TEXT("requestId")), Scenario != 7, Started);
				TestTrue(TEXT("Runtime start acknowledgement completes once with exact outcome"), Completions == 1 && Result == (Scenario != 7));
				if (Scenario == 7) TestTrue(TEXT("Older runtime requests an update instead of silently starting another session"), CompletionMessage.Contains(TEXT("Update NeoStack")));
				TestFalse(TEXT("Accepted restart never claims runtime readiness"), Bridge.Sessions.FindChecked(TEXT("auth-fixture")).bRuntimeReady);
				TestTrue(TEXT("Queued prompt survives retry exactly once"), Bridge.Sessions.FindChecked(TEXT("auth-fixture")).QueuedPrompts.Num() == 1 && Bridge.Sessions.FindChecked(TEXT("auth-fixture")).QueuedPrompts[0] == Queued);
				auto AuthPayload = MakeShared<FJsonObject>(); AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticateSucceeded"));
				auto Record = MakeShared<FJsonObject>(); Record->SetStringField(TEXT("kind"), TEXT("meta")); Record->SetObjectField(TEXT("payload"), AuthPayload);
				AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticationRequired"));
				Bridge.HandleSessionEvent(TEXT("auth-fixture"), Record);
				TestTrue(TEXT("Live requirement exposes typed sign-in need"), Bridge.SessionNeedsAuthentication(TEXT("auth-fixture")));
				AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticateStarted"));
				Bridge.HandleSessionEvent(TEXT("auth-fixture"), Record);
				TestFalse(TEXT("Active authentication clears the choice requirement"), Bridge.SessionNeedsAuthentication(TEXT("auth-fixture")));
				AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticationRequired"));
				Bridge.HandleSessionEvent(TEXT("auth-fixture"), Record);
				AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticateSucceeded"));
				Bridge.HandleSessionEvent(TEXT("auth-fixture"), Record);
				TestTrue(TEXT("Authentication success stays initializing until real ready"), Bridge.Sessions.FindChecked(TEXT("auth-fixture")).LastState == EACPClientState::Initializing && !Bridge.Sessions.FindChecked(TEXT("auth-fixture")).bRuntimeReady);
				TestFalse(TEXT("Successful authentication clears the requirement"), Bridge.SessionNeedsAuthentication(TEXT("auth-fixture")));
				AuthPayload->SetStringField(TEXT("type"), TEXT("acpAuthenticationRequired"));
				auto& Replaying = Bridge.Sessions.FindChecked(TEXT("auth-fixture")); Replaying.bReplaying = true; Replaying.LastState = EACPClientState::Error;
				Bridge.HandleSessionEvent(TEXT("auth-fixture"), Record);
				TestTrue(TEXT("Replayed auth meta never changes live state"), Replaying.LastState == EACPClientState::Error);
				TestFalse(TEXT("Replayed requirement cannot reopen sign-in"), Bridge.SessionNeedsAuthentication(TEXT("auth-fixture")));
				Replaying.bReplaying = false;
			}
			else
			{
				if (Scenario == 9)
				{
					Bridge.Sessions.FindChecked(TEXT("auth-fixture")).AuthenticationRetryOwner->Deadline = 0;
					Bridge.TickAuthenticationRetries(0);
					TestTrue(TEXT("Missing terminal event reaches bounded failure"), Completions == 1 && !Bridge.Sessions.FindChecked(TEXT("auth-fixture")).AuthenticationRetryOwner);
				}
				TestFalse(TEXT("Stale or failed retry never reports success"), Result);
				TestTrue(TEXT("No restart queued after stale/rejected close"), Client->PendingRequests.IsEmpty());
			}
		}
		Bridge.Shutdown(); FPlatformProcess::ClosePipe(ReadPipe, nullptr);
	}
	ADD_LATENT_AUTOMATION_COMMAND(FAuthRetryTickerRetirement(this, MoveTemp(RegisteredTickers)));
	return true;
}
#endif
