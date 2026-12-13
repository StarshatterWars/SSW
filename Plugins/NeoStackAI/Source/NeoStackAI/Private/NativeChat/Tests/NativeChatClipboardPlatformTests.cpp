// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClipboard.h"
#include "NativeChat/Tests/NativeChatOnboardingVerificationTestSupport.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

namespace NeoStackNativeChat::ClipboardPlatformTests
{
struct FStagedOps
{
	int32 Failure = 0; FString Calls, Received;
	bool Prepare(const FString& Text) { Calls += TEXT("P"); Received = Text; return Failure != 1; }
	bool Claim() { Calls += TEXT("C"); return Failure != 2; }
	bool Publish() { Calls += TEXT("W"); return Failure != 3; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatClipboardPlatformContracts, "NeoStack.NativeChat.Clipboard.PlatformContracts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatClipboardPlatformContracts::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace ClipboardPrivate;
	using namespace ClipboardPlatformTests;
	const FString Text = TEXT("Read-only request\nC:/Unreal/\u00e9\u754c");
	for (int32 Failure = 0; Failure <= 3; ++Failure)
	{
		FStagedOps Ops; Ops.Failure = Failure;
		TestEqual(TEXT("A stage failure is never reported as copied"), TryCopyStagedText(Text, Ops), Failure == 0);
		TestEqual(TEXT("Prepare precedes clear; claim precedes publish without retry"), Ops.Calls,
			Failure == 1 ? FString(TEXT("P")) : Failure == 2 ? FString(TEXT("PC")) : FString(TEXT("PCW")));
		TestTrue(TEXT("Staging receives the exact Unicode text"), Ops.Received.Equals(Text, ESearchCase::CaseSensitive));
	}
	// FString::AppendChar(0) intentionally does nothing. Keep an actual interior
	// NUL in a nontruncated FString so the writer's rejection is exercised.
	FString Nul = TEXT("before?after"); Nul[6] = 0;
	TestTrue(TEXT("Malformed fixture retains an embedded NUL and its suffix"), Nul.Len() == 12 && Nul[6] == 0 && Nul[7] == TEXT('a'));
	FString High; High.AppendChar(TCHAR(0xd800)); FString Low; Low.AppendChar(TCHAR(0xdc00));
	for (const FString& Invalid : TArray<FString>{FString(), FString::ChrN(MaxTextCharacters + 1, TEXT('x')), Nul, High, Low})
	{
		FStagedOps Stage;
		TestFalse(TEXT("Invalid text cannot reach platform preparation"), TryCopyStagedText(Invalid, Stage));
		TestTrue(TEXT("Invalid input fails before any platform effects"), Stage.Calls.IsEmpty());
	}
	FString Pair; Pair.AppendChar(TCHAR(0xd83d)); Pair.AppendChar(TCHAR(0xde00)); FStagedOps PairOps;
	TestTrue(TEXT("A valid surrogate pair reaches staging intact"), TryCopyStagedText(Pair, PairOps) && PairOps.Received == Pair);
	TestTrue(TEXT("The exact UTF-16 unit cap is accepted"), ValidText(FString::ChrN(MaxTextCharacters, TEXT('x'))));
#if PLATFORM_WINDOWS || PLATFORM_MAC
	TestTrue(TEXT("Only platforms with implemented checked adapters advertise one"), NativeClipboardCapability() == ENativeClipboardCapability::CheckedWriter);
#else
	TestTrue(TEXT("An absent adapter is explicit, without probing the clipboard"), NativeClipboardCapability() == ENativeClipboardCapability::Unavailable);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatClipboardUnavailableHandoff, "NeoStack.NativeChat.Clipboard.UnavailableHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatClipboardUnavailableHandoff::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingVerificationTests;
	using namespace OnboardingTests;
	{
		FCase C(false, ENativeOnboardingRoute::ClaudeCodeDesktop); int32 ServiceAccesses = 0;
		auto IO = C.IO(); IO.Copy = nullptr;
		IO.GetService = [&]() -> TSharedPtr<NeoStackGuidedCheck::FService> { ++ServiceAccesses; return C.Service; };
		C.Helper = FNativeOnboardingVerification::Create(C.Journey, C.CurrentAttribute(), MoveTemp(IO));
		const auto Target = C.Journey->Target();
		TestFalse(TEXT("Missing copy implementation cannot enable Copy"), C.Helper->HasCopySupport() || C.Helper->CanCopy(Target));
		TestFalse(TEXT("Direct Copy is refused before issuing any challenge"), C.Helper->Copy(Target));
		TestTrue(TEXT("Unavailable copy does not touch service or model truth"), ServiceAccesses == 0 && C.Copies == 0
			&& C.Journey->View().Check == ENativeOnboardingCheck::Idle && !C.Journey->View().bProjectVerified);
		TestTrue(TEXT("Independent explicit app handoff remains offered"), C.Helper->CanOpen(Target));
		TestTrue(TEXT("Synthetic Open uses the actual challenge service without clipboard fallback"), C.Helper->Open(Target)
			&& C.Opens == 1 && C.Copies == 0 && ServiceAccesses == 1 && C.Journey->View().Check == ENativeOnboardingCheck::Waiting);
		TestFalse(TEXT("Waiting copy still refuses and never fabricates an OS result"), C.Helper->Copy(Target));
		TestFalse(TEXT("OS handoff does not establish guided proof"), C.Journey->View().bProjectVerified);
	}
	{
		FManualCase C(ENativeOnboardingRoute::CopilotCLI, false); auto IO = C.IO(); IO.Copy = nullptr;
		C.Helper = FNativeOnboardingVerification::Create(C.Journey, C.CurrentAttribute(), MoveTemp(IO)); const auto Target = C.Journey->Target();
		TestFalse(TEXT("Manual missing adapter refuses Copy without consulting a service"), C.Helper->Copy(Target));
		TestTrue(TEXT("Unavailable is not a transient failed-copy result"), C.ServiceAccesses == 0 && C.Copies == 0
			&& C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready);
		TestFalse(TEXT("Unavailable guidance never suggests retry"), C.Helper->Instruction().ToString().Contains(TEXT("try again"), ESearchCase::IgnoreCase));
		TestTrue(TEXT("Manual Continue is still an unverified pause"), C.Helper->Continue(Target) && C.Journey->View().bPaused
			&& !C.Journey->View().bProjectVerified && !C.Journey->View().bFirstTaskSucceeded);
	}
	{
		FCase C; C.BeforeCurrent = [&] { C.Helper->Shutdown(); };
		TestFalse(TEXT("Capability cannot resurrect a helper retired during admission"), C.Helper->CanCopy(C.Journey->Target()));
		TestFalse(TEXT("Shutdown clears a retained helper's injected copy support"), C.Helper->HasCopySupport());
	}
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("The actual unavailable controls fixture requires Slate.")); return false; }
	{
		FManualCase C(ENativeOnboardingRoute::ClaudeDesktopChat, false); auto IO = C.IO(); IO.Copy = nullptr;
		FNativeOnboardingActions A; A.IsCurrent = C.CurrentAttribute(); A.VerificationForTest = MoveTemp(IO);
		A.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		const auto Widget = BuildNativeOnboarding(C.Journey, MoveTemp(A));
		const auto Copy = Button(Widget, TEXT("NativeOnboarding.ManualCheck"));
		const auto Fallback = StaticCastSharedPtr<SMultiLineEditableTextBox>(Find(Widget, TEXT("NativeOnboarding.ManualFallback")));
		TestTrue(TEXT("Actual Copy is disabled and the manual procedure is selectable"), Copy && !Copy->IsEnabled() && Fallback);
		FString Expected; BuildNativeOnboardingManualCheck(C.Journey->Target(), Expected);
		if (Fallback)
		{
			TestTrue(TEXT("Fallback displays the exact bounded project procedure without a challenge"), Fallback->GetText().ToString().Equals(Expected, ESearchCase::CaseSensitive)
				&& !Expected.Contains(TEXT("challengeId")) && Expected.Len() <= ClipboardPrivate::MaxTextCharacters);
			// Slate's selection extraction joins logical lines using the platform
			// LINE_TERMINATOR (CRLF on Windows). Keep the source-text assertion above
			// exact; only derive the expected selection, never normalize observed text.
			TestFalse(TEXT("The authored manual procedure is LF-only"), Expected.Contains(TEXT("\r")));
			const FString ExpectedSelection = Expected.Replace(TEXT("\n"), LINE_TERMINATOR, ESearchCase::CaseSensitive);
			Fallback->SelectAllText();
			const FString Selected = Fallback->GetSelectedText().ToString();
			TestEqual(TEXT("Selection retains every expected native text unit"), Selected.Len(), ExpectedSelection.Len());
			TestTrue(TEXT("Displayed procedure is exactly selectable without clipboard IO"), Selected.Equals(ExpectedSelection, ESearchCase::CaseSensitive));
		}
		if (Copy) Copy->SimulateClick();
		ShutdownNativeOnboarding(Widget); if (Copy) Copy->SimulateClick();
		TestTrue(TEXT("Retained controls cannot copy or claim verification"), C.Copies == 0 && C.Opens == 0 && C.ServiceAccesses == 0
			&& !C.Journey->View().bProjectVerified && C.Journey->View().ManualCopy == ENativeOnboardingManualCopy::Ready);
	}
	return true;
}
#endif
