// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPSessionTypes.h"

class FJsonObject;
class FNeoStackChatStore;
struct FNeoStackStoredMessagePage;
namespace NeoStackNativeChat
{
class FBackgroundJobCancellation;

// The writer is used on one worker at a time. Each input page is owned and
// bounded by its source; the complete transcript is never materialized in RAM.
struct FNativeTranscriptExport
{
	FNativeTranscriptExport() = default;
	~FNativeTranscriptExport();
	FNativeTranscriptExport(const FNativeTranscriptExport&) = delete;
	FNativeTranscriptExport& operator=(const FNativeTranscriptExport&) = delete;
	// Last-owner cleanup also covers abandoned queued jobs and an operation
	// waiting for a runtime callback at module shutdown. A running writer owns a
	// strong capture, so its files cannot be removed while it is still writing.
	FString Directory, MarkdownPath, JournalPath;
	FString MarkdownTemporary, JournalTemporary;
	FString LastRuntimeSection;
	TArray<FString> OwnedImageFiles;
	int32 MessagesWritten = 0;
	int32 RecordsWritten = 0;
	bool bPublished = false;
};
bool StartTranscriptExport(FNativeTranscriptExport& Export, const FACPSessionMetadata& Metadata, FString& Error,
	const FString& ExportRoot = FString());
bool AppendStoredExportPage(FNativeTranscriptExport& Export, const FString& SessionId,
	const TArray<FACPChatMessage>& Messages, FString& Error);
bool AppendRuntimeExportPage(FNativeTranscriptExport& Export, const TSharedPtr<FJsonObject>& Page,
	FString& OutNextCursor, FString& Error);
bool FinishTranscriptExport(FNativeTranscriptExport& Export, bool bRuntime, FString& Error);
void DiscardTranscriptExport(const FNativeTranscriptExport& Export);

// Pure helpers shared by the writer and its tests. Text and tool results are
// written in full.
FString ExportMessageMarkdown(const FACPChatMessage& Message);
bool ValidateStoredExportPage(const FNeoStackStoredMessagePage& Page, int32 After, FString& Error);
bool ValidateStoredExportCompletion(FNeoStackChatStore& Store, const FACPSessionMetadata& Started,
	int32 MessagesWritten, FString& Error);
bool IsAdvancingRuntimeExportCursor(const FString& Previous, const FString& Next);
bool BuildNativeTerminalCommand(const FString& RegistryId, const FString& AgentName,
	const FString& ProviderSessionId, FString& OutCommand, FString& Error);

struct FNativeTerminalIdentity
{
	FString SessionId, AgentName, ProviderSessionId, WorkingDirectory;
};
// Only a current row for this exact chat can supersede freshly read metadata.
bool ApplyNativeTerminalIdentity(FACPSessionMetadata& Metadata, FString& WorkingDirectory,
	const FNativeTerminalIdentity& Current);
#if WITH_DEV_AUTOMATION_TESTS
bool ExerciseNativePublishedCleanupRejectionForTest(const TSharedRef<FNativeTranscriptExport, ESPMode::ThreadSafe>& Published);
#endif
}
