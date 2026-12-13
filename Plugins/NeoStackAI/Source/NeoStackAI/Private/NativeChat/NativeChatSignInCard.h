// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;

namespace NeoStackNativeChat
{
/** What the chat's sign-in card shows for the selected chat. */
struct FSignInCardView
{
	bool bVisible = false;
	FString AgentName;
	/** A terminal sign-in is running in the runtime. */
	bool bRunning = false;
	/** The sign-in link, https:// only. */
	FString Url;
	/** The running sign-in waits for a pasted code. */
	bool bAwaitingInput = false;
	/** The last attempt failed with this reason. */
	FString Failure;
	/** The most recent meaningful line the sign-in printed. */
	FString Detail;
};

/** Pure: the card for a chat's sign-in state. It shows while the chat needs sign-in,
 *  while a sign-in runs, and after one fails. */
FSignInCardView ResolveSignInCardView(const FString& AgentName, bool bNeedsAuthentication,
	const TOptional<FRuntimeHostSessionBridge::FAuthProgress>& Progress, const FString& Failure);

/** The sign-in method a chat card preselects: the account login each agent's own
 *  setup uses. Empty lets the picker choose. */
FString PreferredSignInMethod(const FString& ProviderId);
}

/** A card above the composer that turns a signed-out chat into one sign-in step:
 *  start sign-in, open the sign-in page, and paste the code the page shows. */
class SNativeChatSignInCard : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnSubmitCode, const FString& /*Code*/, FText& /*OutError*/);
	DECLARE_DELEGATE_OneParam(FOnOpenUrl, const FString& /*Url*/);
	SLATE_BEGIN_ARGS(SNativeChatSignInCard) {}
		SLATE_ATTRIBUTE(NeoStackNativeChat::FSignInCardView, View)
		SLATE_EVENT(FSimpleDelegate, OnSignIn)
		SLATE_EVENT(FOnOpenUrl, OnOpenUrl)
		SLATE_EVENT(FOnSubmitCode, OnSubmitCode)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	/** The submit result arrives later; a non-empty error is shown under the code box. */
	void SetSubmitError(const FText& Error);
	bool SubmitCodeForTest(const FString& Code);
	FText GetSubmitErrorForTest() const { return SubmitError; }

private:
	NeoStackNativeChat::FSignInCardView Current() const { return View.Get(); }
	FText Title() const;
	FText Body() const;
	FReply Submit();
	TAttribute<NeoStackNativeChat::FSignInCardView> View;
	FSimpleDelegate OnSignIn;
	FOnOpenUrl OnOpenUrl;
	FOnSubmitCode OnSubmitCode;
	TSharedPtr<SEditableTextBox> CodeBox;
	FText SubmitError;
};
