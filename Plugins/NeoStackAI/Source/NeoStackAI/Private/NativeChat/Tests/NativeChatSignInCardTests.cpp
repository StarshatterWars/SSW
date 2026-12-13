// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatSignInCard.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSignInCardTest, "NeoStack.NativeChat.AgentAuth.SignInCard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSignInCardTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using FProgress = FRuntimeHostSessionBridge::FAuthProgress;
	TestFalse(TEXT("A signed-in chat shows no card"), ResolveSignInCardView(TEXT("Claude Code"), false, {}, {}).bVisible);
	const auto Needed = ResolveSignInCardView(TEXT("Claude Code"), true, {}, {});
	TestTrue(TEXT("A chat that needs sign-in shows the card"), Needed.bVisible && !Needed.bRunning && Needed.Failure.IsEmpty());
	const auto Failed = ResolveSignInCardView(TEXT("Claude Code"), true, {}, TEXT("Sign-in exited with code 1"));
	TestEqual(TEXT("A failed attempt keeps its reason"), Failed.Failure, FString(TEXT("Sign-in exited with code 1")));
	TestEqual(TEXT("Unnamed agents read naturally"), ResolveSignInCardView(FString(), true, {}, {}).AgentName, FString(TEXT("the agent")));

	FProgress Progress;
	Progress.Url = TEXT("https://claude.com/cai/oauth/authorize?state=s");
	Progress.bAwaitingInput = true;
	Progress.Tail = {TEXT("Opening browser to sign in"), TEXT("If the browser didn't open, visit: https://claude.com/x"), TEXT(""),
		TEXT("Paste code here if prompted > ")};
	const auto Running = ResolveSignInCardView(TEXT("Claude Code"), false, Progress, TEXT("old reason"));
	TestTrue(TEXT("A running sign-in shows even after the requirement cleared"), Running.bVisible && Running.bRunning);
	TestTrue(TEXT("Running shows the link and the code box"), Running.bAwaitingInput && Running.Url == Progress.Url);
	TestEqual(TEXT("The detail skips the link and the prompt"), Running.Detail, FString(TEXT("Opening browser to sign in")));
	TestTrue(TEXT("A running attempt hides the old reason"), Running.Failure.IsEmpty());

	TestEqual(TEXT("Claude preselects the subscription login"), PreferredSignInMethod(TEXT("claude-code")), FString(TEXT("claude-ai-login")));
	TestEqual(TEXT("Codex keeps ChatGPT"), PreferredSignInMethod(TEXT("codex")), FString(TEXT("chat-gpt")));
	TestTrue(TEXT("Other agents let the picker choose"), PreferredSignInMethod(TEXT("gemini")).IsEmpty());

	// The widget: code submission, errors, and the handoffs.
	FSignInCardView View = Running;
	TArray<FString> Submitted; FString Opened; int32 SignIns = 0; bool bReject = false;
	const auto Card = SNew(SNativeChatSignInCard)
		.View_Lambda([&View] { return View; })
		.OnSignIn_Lambda([&SignIns] { ++SignIns; })
		.OnOpenUrl_Lambda([&Opened](const FString& Url) { Opened = Url; })
		.OnSubmitCode_Lambda([&](const FString& Code, FText& OutError)
		{
			Submitted.Add(Code);
			if (bReject) OutError = FText::FromString(TEXT("No sign-in is waiting for a code in this chat."));
			return !bReject;
		});
	TestFalse(TEXT("An empty code is refused"), Card->SubmitCodeForTest(TEXT("   ")));
	TestTrue(TEXT("An empty code explains itself"), !Card->GetSubmitErrorForTest().IsEmpty() && Submitted.IsEmpty());
	TestTrue(TEXT("A code is submitted trimmed"), Card->SubmitCodeForTest(TEXT("  code#state ")) && Submitted.Last() == TEXT("code#state"));
	TestTrue(TEXT("Success clears the error"), Card->GetSubmitErrorForTest().IsEmpty());
	bReject = true;
	TestFalse(TEXT("A refused code reports it"), Card->SubmitCodeForTest(TEXT("late")));
	TestEqual(TEXT("The refusal reason is shown"), Card->GetSubmitErrorForTest().ToString(),
		FString(TEXT("No sign-in is waiting for a code in this chat.")));
	Card->SetSubmitError(FText::GetEmpty());
	TestTrue(TEXT("An async result can clear the error"), Card->GetSubmitErrorForTest().IsEmpty());
	return true;
}
#endif
