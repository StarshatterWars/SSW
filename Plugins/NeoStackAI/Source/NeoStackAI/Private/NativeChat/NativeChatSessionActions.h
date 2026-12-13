// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

class SWidget;
namespace NeoStackNativeChat
{
enum class ENativeSessionAction : uint8 { Rename, Delete, ExportMarkdown, TerminalCommand, StopRemoteControl };
struct FNativeSessionActionResult
{
	FString SessionId;
	ENativeSessionAction Action = ENativeSessionAction::Rename;
	bool bSuccess = false;
	bool bCancelled = false;
	FText Message;
	FString SavedPath;
	FString Command;
};
DECLARE_DELEGATE_OneParam(FOnNativeSessionActionComplete, const FNativeSessionActionResult&);

// Nonmodal, session-scoped action dialog. Bind Completion with CreateSP or
// CreateSPLambda; it can outlive the selected chat and the calling panel.
void OpenNativeSessionAction(ENativeSessionAction Action, const FString& SessionId, const FString& Title,
	const TSharedRef<SWidget>& Parent, FOnNativeSessionActionComplete Completion);
// Before the module-owned background jobs are drained and the store closes.
void ShutdownNativeSessionActions();
// Reconcile already-submitted mutations after the shared jobs have drained.
void FinalizeNativeSessionActionsShutdown();
#if WITH_DEV_AUTOMATION_TESTS
// Local operation only: exercises actual late-page acceptance guards without
// sending requests or mutating a user's chat or the production worker service.
bool ExerciseNativeSessionActionCompletionIsolationForTest();
bool ExerciseNativeMutationReceiptCancellationForTest(TFunction<bool()> Mutation);
#endif

// Admission is not completion. The manager keeps unsaved state on failure and
// delivers the completion on the game thread after the final checkpoint.
bool CloseNativeSession(const FString& SessionId, TFunction<void(bool, const FString&)> Completion, FString& Error);
}
