// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/BridgeAuthProgress.h"
#include "AgentRuntime/Tests/RuntimeHostWriterTestSupport.h"
#include "HAL/PlatformProcess.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// Named, not anonymous: in a unity build these would become global names.
namespace NativeTerminalSignInTestsPrivate
{
TSharedRef<FJsonObject> Event(const TCHAR* Kind, const TSharedRef<FJsonObject>& Payload)
{
	auto Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), Kind);
	Record->SetObjectField(TEXT("payload"), Payload);
	return Record;
}

TSharedRef<FJsonObject> Meta(const TCHAR* Type)
{
	auto Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("type"), Type);
	return Payload;
}

TSharedRef<FJsonObject> State(const TCHAR* RuntimeState, const FString& ErrorMessage = FString())
{
	auto Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("runtimeState"), RuntimeState);
	Frame->SetStringField(TEXT("turnState"), TEXT("idle"));
	if (!ErrorMessage.IsEmpty())
	{
		auto Error = MakeShared<FJsonObject>();
		Error->SetStringField(TEXT("message"), ErrorMessage);
		Frame->SetObjectField(TEXT("error"), Error);
	}
	return Frame;
}

TSharedRef<FJsonObject> Progress(const FString& Url, bool bAwaiting, const TArray<FString>& Tail)
{
	auto Payload = Meta(TEXT("acpAuthenticateProgress"));
	Payload->SetStringField(TEXT("methodId"), TEXT("claude-ai-login"));
	Payload->SetStringField(TEXT("url"), Url);
	Payload->SetBoolField(TEXT("awaitingInput"), bAwaiting);
	TArray<TSharedPtr<FJsonValue>> Lines;
	for (const FString& Line : Tail) Lines.Add(MakeShared<FJsonValueString>(Line));
	Payload->SetArrayField(TEXT("tail"), Lines);
	return Payload;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalSignInHelpersTest, "NeoStack.NativeChat.AgentAuth.TerminalSignInHelpers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTerminalSignInHelpersTest::RunTest(const FString&)
{
	using namespace NativeTerminalSignInTestsPrivate;
	TestFalse(TEXT("Nothing to resend without a prompt"), NeoStackBridgeAuth::CloneForResend(nullptr).IsValid());
	auto Presentation = MakeShared<FJsonObject>();
	Presentation->SetStringField(TEXT("commandId"), TEXT("prompt-a"));
	Presentation->SetStringField(TEXT("messageId"), TEXT("00000000-0000-0000-0000-000000000001"));
	Presentation->SetStringField(TEXT("displayText"), TEXT("Hello"));
	auto Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("sessionId"), TEXT("chat"));
	Params->SetStringField(TEXT("commandId"), TEXT("prompt-a"));
	Params->SetObjectField(TEXT("presentation"), Presentation);
	const auto Resend = NeoStackBridgeAuth::CloneForResend(Params);
	const FString CommandId = Resend->GetStringField(TEXT("commandId"));
	TestTrue(TEXT("A resend is a new command"), CommandId.StartsWith(TEXT("prompt-")) && CommandId != TEXT("prompt-a"));
	const auto ResentPresentation = Resend->GetObjectField(TEXT("presentation"));
	TestEqual(TEXT("Presentation follows the new command"), ResentPresentation->GetStringField(TEXT("commandId")), CommandId);
	TestNotEqual(TEXT("The resent message has its own id"), ResentPresentation->GetStringField(TEXT("messageId")),
		FString(TEXT("00000000-0000-0000-0000-000000000001")));
	TestEqual(TEXT("Display text is kept"), ResentPresentation->GetStringField(TEXT("displayText")), FString(TEXT("Hello")));
	TestEqual(TEXT("The original prompt is untouched"), Presentation->GetStringField(TEXT("commandId")), FString(TEXT("prompt-a")));

	TArray<FString> Tail;
	for (int32 Index = 0; Index < 60; ++Index) Tail.Add(FString::Printf(TEXT("line %d"), Index));
	Tail.Add(FString::ChrN(1000, TEXT('x')));
	auto Parsed = NeoStackBridgeAuth::ParseProgress(*Progress(TEXT("https://claude.com/cai/oauth/authorize?state=s"), true, Tail));
	TestEqual(TEXT("Link kept"), Parsed.Url, FString(TEXT("https://claude.com/cai/oauth/authorize?state=s")));
	TestTrue(TEXT("Waiting for a code"), Parsed.bAwaitingInput);
	TestEqual(TEXT("Tail bounded to the newest lines"), Parsed.Tail.Num(), 40);
	TestEqual(TEXT("Long lines bounded"), Parsed.Tail.Last().Len(), 300);
	for (const TCHAR* Unsafe : {TEXT("javascript:alert(1)"), TEXT("http://example.com"), TEXT("https://a b"), TEXT("https://")})
	{
		TestTrue(FString::Printf(TEXT("Unsafe link dropped: %s"), Unsafe),
			NeoStackBridgeAuth::ParseProgress(*Progress(Unsafe, false, {})).Url.IsEmpty());
	}
	TestEqual(TEXT("Shared adapter log is not a user reason"),
		NeoStackBridgeAuth::FailureReason(TEXT("Claude Subscription: Sign-in exited with code 1: Invalid code\nadapter stderr (shared):\nnoise")),
		FString(TEXT("Claude Subscription: Sign-in exited with code 1: Invalid code")));
	TestEqual(TEXT("Reasons are bounded"), NeoStackBridgeAuth::FailureReason(FString::ChrN(900, TEXT('y'))).Len(), 402);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTerminalSignInBridgeTest, "NeoStack.NativeChat.AgentAuth.TerminalSignIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTerminalSignInBridgeTest::RunTest(const FString&)
{
	using namespace NativeTerminalSignInTestsPrivate;
	// An isolated bridge: no singleton client, provider, or real prompt.
	FRuntimeHostSessionBridge Bridge;
	Bridge.Client = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();
	const auto Client = Bridge.Client; void* ReadPipe = nullptr;
	if (!TestTrue(TEXT("Isolated request pipe"), FRuntimeHostWriter::CreateInputPipe(ReadPipe, Client->StdinWritePipe) && Client->StartWriter())) return false;
	Client->State = FRuntimeHostClient::EState::Ready;
	Client->bSupportsAuthInput = true;
	const FString Id = TEXT("sign-in-fixture");
	auto Read = [&]() -> TSharedPtr<FJsonObject>
	{
		TSharedPtr<FJsonObject> Request;
		TestTrue(TEXT("Admitted request decodes"), FJsonSerializer::Deserialize(
			TJsonReaderFactory<>::Create(NeoStackRuntimeWriterTest::ReadAdmitted(*Client->Writer, ReadPipe)), Request));
		return Request;
	};
	auto& Session = Bridge.Sessions.Add(Id);
	Session.AgentName = TEXT("Claude Code");
	Session.LastState = EACPClientState::Prompting;
	Session.bRuntimeReady = true;
	auto Sent = MakeShared<FJsonObject>();
	Sent->SetStringField(TEXT("sessionId"), Id);
	Sent->SetStringField(TEXT("commandId"), TEXT("prompt-original"));
	Session.LastPromptParams = Sent;

	// A replayed signed-out turn is history, never a live sign-in request.
	auto Expired = MakeShared<FJsonObject>();
	Expired->SetStringField(TEXT("type"), TEXT("turnError"));
	Expired->SetStringField(TEXT("message"), TEXT("Internal error"));
	Expired->SetNumberField(TEXT("code"), -32000);
	Expired->SetBoolField(TEXT("authRequired"), true);
	Session.bReplaying = true;
	Bridge.HandleSessionEvent(Id, Event(TEXT("turnError"), Expired));
	TestFalse(TEXT("Replay does not ask for sign-in"), Bridge.SessionNeedsAuthentication(Id));
	TestFalse(TEXT("Replay does not stage a resend"), Bridge.Sessions.FindChecked(Id).AuthResendPrompt.IsValid());
	Bridge.Sessions.FindChecked(Id).bReplaying = false;

	// The live expired-login turn.
	Bridge.HandleSessionEvent(Id, Event(TEXT("turnError"), Expired));
	TestTrue(TEXT("The chat now needs sign-in"), Bridge.SessionNeedsAuthentication(Id));
	const auto Staged = Bridge.Sessions.FindChecked(Id).AuthResendPrompt;
	TestTrue(TEXT("The failed prompt is staged under a new command"), Staged.IsValid()
		&& Staged->GetStringField(TEXT("commandId")) != TEXT("prompt-original"));
	Bridge.HandleSessionState(Id, State(TEXT("failed"), TEXT("Sign in to continue. Internal error")));
	TestTrue(TEXT("Ending the session keeps the requirement"), Bridge.SessionNeedsAuthentication(Id));
	TestTrue(TEXT("No sign-in attempt failed yet"), Bridge.GetAuthFailure(Id).IsEmpty());
	FString Error;
	TestFalse(TEXT("No code box without a running sign-in"), Bridge.SubmitAuthInput(Id, TEXT("code"), nullptr, &Error));

	// First attempt: runs, asks for a code, then fails.
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Meta(TEXT("acpAuthenticationRequired"))));
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Meta(TEXT("acpAuthenticateStarted"))));
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Progress(TEXT("https://claude.com/cai/oauth/authorize?state=s"), true,
		{TEXT("Opening browser to sign in"), TEXT("Paste code here if prompted > ")})));
	const auto Running = Bridge.GetAuthProgress(Id);
	TestTrue(TEXT("Progress is visible"), Running.IsSet() && Running->bAwaitingInput
		&& Running->Url == TEXT("https://claude.com/cai/oauth/authorize?state=s"));
	TestTrue(TEXT("Waiting for sign-in is shown as initializing"), Bridge.Sessions.FindChecked(Id).LastState == EACPClientState::Initializing);
	TestFalse(TEXT("A multi-line code is refused locally"), Bridge.SubmitAuthInput(Id, TEXT("a\nb"), nullptr, &Error));
	TestTrue(TEXT("Nothing was sent for a refused code"), Client->PendingRequests.IsEmpty());
	bool bAccepted = false;
	TestTrue(TEXT("A pasted code is sent"), Bridge.SubmitAuthInput(Id, TEXT("  code#state  "),
		[&](bool bOk, const FString&) { bAccepted = bOk; }, &Error));
	const auto Input = Read();
	TestTrue(TEXT("The code goes to runtime.auth_input, trimmed"), Input && Input->GetStringField(TEXT("method")) == TEXT("runtime.auth_input")
		&& Input->GetObjectField(TEXT("params"))->GetStringField(TEXT("text")) == TEXT("code#state")
		&& Input->GetObjectField(TEXT("params"))->GetStringField(TEXT("sessionId")) == Id);
	auto Reply = MakeShared<FJsonObject>(); Reply->SetStringField(TEXT("t"), TEXT("response"));
	Reply->SetStringField(TEXT("requestId"), Input->GetStringField(TEXT("requestId"))); Reply->SetBoolField(TEXT("ok"), true);
	auto Result = MakeShared<FJsonObject>(); Result->SetBoolField(TEXT("sent"), true); Reply->SetObjectField(TEXT("result"), Result);
	Client->HandleFrameOnGameThread(Reply);
	TestTrue(TEXT("The completion reports the delivery"), bAccepted);
	Bridge.HandleSessionState(Id, State(TEXT("failed"),
		TEXT("Claude Subscription: Sign-in exited with code 1: Invalid code\nadapter stderr (shared):\nnoise")));
	TestTrue(TEXT("A failed sign-in still needs sign-in"), Bridge.SessionNeedsAuthentication(Id));
	TestFalse(TEXT("A failed sign-in has no progress"), Bridge.GetAuthProgress(Id).IsSet());
	TestEqual(TEXT("The reason is kept without the adapter log"), Bridge.GetAuthFailure(Id),
		FString(TEXT("Claude Subscription: Sign-in exited with code 1: Invalid code")));
	TestTrue(TEXT("The prompt stays staged after a failed sign-in"), Bridge.Sessions.FindChecked(Id).AuthResendPrompt == Staged);

	// Second attempt succeeds: the staged prompt goes out once, first.
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Meta(TEXT("acpAuthenticateStarted"))));
	TestTrue(TEXT("A new attempt clears the old reason"), Bridge.GetAuthFailure(Id).IsEmpty());
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Progress(TEXT("javascript:alert(1)"), false, {TEXT("Opening browser")})));
	TestTrue(TEXT("An unsafe link never reaches the UI"), Bridge.GetAuthProgress(Id).IsSet() && Bridge.GetAuthProgress(Id)->Url.IsEmpty());
	Bridge.HandleSessionEvent(Id, Event(TEXT("meta"), Meta(TEXT("acpAuthenticateSucceeded"))));
	TestFalse(TEXT("Signed in"), Bridge.SessionNeedsAuthentication(Id));
	Bridge.Sessions.FindChecked(Id).bRuntimeReady = false;
	Bridge.HandleSessionState(Id, State(TEXT("ready")));
	const auto Resent = Read();
	TestTrue(TEXT("The failed prompt is sent again under its new command"), Resent
		&& Resent->GetStringField(TEXT("method")) == TEXT("session.prompt")
		&& Resent->GetObjectField(TEXT("params"))->GetStringField(TEXT("commandId")) == Staged->GetStringField(TEXT("commandId")));
	TestFalse(TEXT("The resend is consumed"), Bridge.Sessions.FindChecked(Id).AuthResendPrompt.IsValid());
	Bridge.Sessions.FindChecked(Id).bRuntimeReady = false;
	Bridge.HandleSessionState(Id, State(TEXT("ready")));
	TestTrue(TEXT("A later ready never resends again"), Client->PendingRequests.Num() == 1);
	auto PromptReply = MakeShared<FJsonObject>(); PromptReply->SetStringField(TEXT("t"), TEXT("response"));
	PromptReply->SetStringField(TEXT("requestId"), Resent->GetStringField(TEXT("requestId"))); PromptReply->SetBoolField(TEXT("ok"), true);
	PromptReply->SetObjectField(TEXT("result"), MakeShared<FJsonObject>());
	Client->HandleFrameOnGameThread(PromptReply);
	TestTrue(TEXT("Nothing is left pending"), Client->PendingRequests.IsEmpty());

	Bridge.Shutdown(); FPlatformProcess::ClosePipe(ReadPipe, nullptr);
	return true;
}
#endif
