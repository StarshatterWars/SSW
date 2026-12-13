// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSignInCard.h"
#include "NativeChat/NativeChatDesign.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeChatSignIn"

// No file-scope using-directive: the release compiles every file of a module as
// one unity file, where it would leak NeoStackNativeChat names into later files.

namespace NeoStackNativeChat
{
FSignInCardView ResolveSignInCardView(const FString& AgentName, bool bNeedsAuthentication,
	const TOptional<FRuntimeHostSessionBridge::FAuthProgress>& Progress, const FString& Failure)
{
	FSignInCardView View;
	View.AgentName = AgentName.IsEmpty() ? FString(TEXT("the agent")) : AgentName.Left(160);
	if (Progress.IsSet())
	{
		View.bVisible = View.bRunning = true;
		View.Url = Progress->Url;
		View.bAwaitingInput = Progress->bAwaitingInput;
		// The last line that says something: not the link (a button opens it) and
		// not the prompt itself (the code box answers it).
		for (int32 Index = Progress->Tail.Num() - 1; Index >= 0; --Index)
		{
			const FString Line = Progress->Tail[Index].TrimStartAndEnd();
			const bool bPrompt = Index == Progress->Tail.Num() - 1 && Progress->bAwaitingInput;
			if (Line.IsEmpty() || bPrompt || Line.Contains(TEXT("https://"))) continue;
			View.Detail = Line;
			break;
		}
		return View;
	}
	View.Failure = Failure;
	View.bVisible = bNeedsAuthentication;
	return View;
}

FString PreferredSignInMethod(const FString& ProviderId)
{
	if (ProviderId == TEXT("codex")) return TEXT("chat-gpt");
	if (ProviderId == TEXT("claude-code")) return TEXT("claude-ai-login");
	return FString();
}
}

void SNativeChatSignInCard::Construct(const FArguments& InArgs)
{
	using namespace NeoStackNativeChat;
	View = InArgs._View;
	OnSignIn = InArgs._OnSignIn;
	OnOpenUrl = InArgs._OnOpenUrl;
	OnSubmitCode = InArgs._OnSubmitCode;
	const auto& Design = FNativeChatDesign::Get();
	const auto Visible = [this](bool bShow) { return bShow ? EVisibility::Visible : EVisibility::Collapsed; };

	ChildSlot
	[
		SNew(SBox).Tag("NativeChat.SignInCard")
		.Visibility_Lambda([this, Visible] { return Visible(Current().bVisible); })
		[MakeNativeDesignCard(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(STextBlock).Tag("NativeChat.SignInCard.Title").Font(Design.LabelFont).AutoWrapText(true)
				.Text_Lambda([this] { return Title(); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[SNew(STextBlock).Tag("NativeChat.SignInCard.Body").Font(Design.BodyFont).ColorAndOpacity(Design.MutedText).AutoWrapText(true)
				.Text_Lambda([this] { return Body(); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[SNew(STextBlock).Tag("NativeChat.SignInCard.Detail").Font(Design.HelperFont).ColorAndOpacity(Design.MutedText)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility_Lambda([this, Visible] { return Visible(Current().bRunning && !Current().Detail.IsEmpty()); })
				.Text_Lambda([this] { return FText::FromString(Current().Detail); })
				.ToolTipText_Lambda([this] { return FText::FromString(Current().Detail); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
			[SNew(SHorizontalBox).Tag("NativeChat.SignInCard.Code")
				.Visibility_Lambda([this, Visible] { return Visible(Current().bRunning && Current().bAwaitingInput); })
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SAssignNew(CodeBox, SEditableTextBox).Font(Design.BodyFont)
					.HintText(LOCTEXT("PasteCodeHint", "Paste the code from the sign-in page"))
					.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Commit)
					{ if (Commit == ETextCommit::OnEnter) Submit(); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0).VAlign(VAlign_Center)
				[MakeNativeDesignAction({LOCTEXT("SubmitCode", "Submit"), LOCTEXT("SubmitCodeHint", "Send the code to the running sign-in."),
					FOnClicked::CreateSP(this, &SNativeChatSignInCard::Submit), true, ENativeDesignEmphasis::Primary,
					ENativeDesignIcon::None, TEXT("NativeChat.SignInCard.SubmitCode")})]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[SNew(STextBlock).Tag("NativeChat.SignInCard.Error").Font(Design.HelperFont).AutoWrapText(true)
				.Visibility_Lambda([this, Visible] { return Visible(Current().bRunning && !SubmitError.IsEmpty()); })
				.Text_Lambda([this] { return SubmitError; })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[SNew(SBox).Visibility_Lambda([this, Visible] { return Visible(!Current().bRunning); })
					[MakeNativeDesignAction({LOCTEXT("SignInAction", "Sign in"), LOCTEXT("SignInActionHint", "Choose how to sign in, then this chat continues."),
						FOnClicked::CreateSPLambda(this, [this] { OnSignIn.ExecuteIfBound(); return FReply::Handled(); }), true,
						ENativeDesignEmphasis::Primary, ENativeDesignIcon::Person, TEXT("NativeChat.SignInCard.SignIn")})]]
				+ SHorizontalBox::Slot().AutoWidth()
				[SNew(SBox).Visibility_Lambda([this, Visible] { return Visible(Current().bRunning && !Current().Url.IsEmpty()); })
					[MakeNativeDesignAction({LOCTEXT("OpenSignInPage", "Open sign-in page"),
						LOCTEXT("OpenSignInPageHint", "Open the sign-in page in your default browser."),
						FOnClicked::CreateSPLambda(this, [this]
						{
							const FString Url = Current().Url;
							if (Url.StartsWith(TEXT("https://"), ESearchCase::CaseSensitive)) OnOpenUrl.ExecuteIfBound(Url);
							return FReply::Handled();
						}), true, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::External, TEXT("NativeChat.SignInCard.OpenPage")})]]]
		, FMargin(12))]
	];
}

FText SNativeChatSignInCard::Title() const
{
	using namespace NeoStackNativeChat;
	const FSignInCardView Shown = Current();
	const FFormatNamedArguments Args{{TEXT("Agent"), FText::FromString(Shown.AgentName)}};
	return Shown.bRunning
		? FText::Format(LOCTEXT("SignInRunningTitle", "Signing in to {Agent}"), Args)
		: FText::Format(LOCTEXT("SignInNeededTitle", "Sign in to {Agent} to continue"), Args);
}

FText SNativeChatSignInCard::Body() const
{
	using namespace NeoStackNativeChat;
	const FSignInCardView Shown = Current();
	if (Shown.bRunning)
	{
		return Shown.bAwaitingInput
			? LOCTEXT("SignInAwaitingCode", "Finish signing in in your browser. If the page shows a code, paste it here.")
			: LOCTEXT("SignInInBrowser", "Finish signing in in your browser. This chat continues when you are done.");
	}
	if (!Shown.Failure.IsEmpty())
	{
		return FText::Format(LOCTEXT("SignInFailed", "Sign-in didn't finish: {Reason}"),
			FFormatNamedArguments{{TEXT("Reason"), FText::FromString(Shown.Failure)}});
	}
	return FText::Format(LOCTEXT("SignInExpired", "{Agent} isn't signed in, or its sign-in expired. Sign in to keep chatting."),
		FFormatNamedArguments{{TEXT("Agent"), FText::FromString(Shown.AgentName)}});
}

void SNativeChatSignInCard::SetSubmitError(const FText& Error)
{
	SubmitError = Error;
}

FReply SNativeChatSignInCard::Submit()
{
	SubmitCodeForTest(CodeBox ? CodeBox->GetText().ToString() : FString());
	return FReply::Handled();
}

bool SNativeChatSignInCard::SubmitCodeForTest(const FString& Code)
{
	const FString Trimmed = Code.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		SubmitError = LOCTEXT("SignInCodeEmpty", "Paste the code from the sign-in page first.");
		return false;
	}
	if (!OnSubmitCode.IsBound()) return false;
	FText Error;
	if (!OnSubmitCode.Execute(Trimmed, Error))
	{
		SubmitError = Error.IsEmpty() ? LOCTEXT("SignInCodeRejected", "The code could not be sent. Try again.") : Error;
		return false;
	}
	SubmitError = FText::GetEmpty();
	if (CodeBox) CodeBox->SetText(FText::GetEmpty());
	return true;
}

#undef LOCTEXT_NAMESPACE
