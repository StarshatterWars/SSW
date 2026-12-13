// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Input/Events.h"
#include "Input/Reply.h"
class SWidget;
struct FACPClipboardImageCapture;
namespace NeoStackNativeChat
{
enum class ECompletionKeyResult { Unhandled, Changed, Accept, Dismiss };
class FNativeComposerCompletions
{
public:
	void Update(const FString& Session, const FString& Query, const TArray<FACPSlashCommand>* Commands);
	bool Continue(const FString& Session, const FString& Query, const TArray<FACPSlashCommand>* Commands, uint64 ExpectedGeneration);
	bool IsSearching() const { return bSearching; }
	int32 RetainedQueryCharacters() const { return SourceQuery.Len(); }
	ECompletionKeyResult Key(const FKeyEvent& Event, bool bComposing);
	FString Accept(const FString& Session, const FString& Query, uint64 ExpectedGeneration, int32 Index) const;
	void Dismiss();
	TArray<FACPSlashCommand> Matches;
	int32 Selected = 0;
	uint64 Generation = 0;
private:
	FString OwnerSession, SourceQuery;
	int32 NextCommand = 0;
	bool bSearching = false;
};
TSharedRef<SWidget> BuildNativeAttachmentChip(const FString& Name, FSimpleDelegate Remove);
#if WITH_DEV_AUTOMATION_TESTS
void ConfigureNativeCompletionsForTest(const TSharedRef<SWidget>& Widget, const FString& Session, const TArray<FACPSlashCommand>& Commands);
void SetNativeComposerEnterForTest(const TSharedRef<SWidget>& Widget, bool Enabled);
FReply NativeComposerKeyForTest(const TSharedRef<SWidget>& Widget, const FKeyEvent& Event);
void SeedNativePromptRecallForTest(const TSharedRef<SWidget>& Widget, const TArray<FString>& Prompts);
void CompleteNativePromptForTest(const TSharedRef<SWidget>& Widget, const FString& Json, bool bTextOnly=true, bool bStaleOwner=false);
void SelectNativeRecallSessionForTest(const TSharedRef<SWidget>& Widget, const FString& Session, bool bAcceptedResume=false);
int32 NativePromptRecallCountForTest(const TSharedRef<SWidget>& Widget);
bool NativePromptRecallParkedForTest(const TSharedRef<SWidget>& Widget);
// Injects owned fixture bytes only; rendering tests must not access the user's clipboard.
void SetNativeClipboardCaptureForTest(const TSharedRef<SWidget>& Widget, TFunction<FACPClipboardImageCapture()> Capture);
#endif
}
