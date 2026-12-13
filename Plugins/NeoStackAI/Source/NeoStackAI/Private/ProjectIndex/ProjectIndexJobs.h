// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ProjectIndexTypes.h"
#include <atomic>

namespace NeoStackProjectIndex
{
// Cancel and final publication race through one claim. Once commit begins the
// UI must say finishing, not promise cancellation of a committed generation.
struct FWorkControl
{
	enum class EState : uint8 { Working, Cancelled, Committing };
	std::atomic<EState> State{EState::Working};
	std::atomic<int32> Processed{0}, Total{0}, Skipped{0};
	bool Cancel() { EState Expected = EState::Working; return State.compare_exchange_strong(Expected, EState::Cancelled); }
	bool IsCancelled() const { return State.load() == EState::Cancelled; }
	bool TryBeginCommit() { EState Expected = EState::Working; return State.compare_exchange_strong(Expected, EState::Committing); }
	bool CanCancel() const { return State.load() == EState::Working; }
};
using FWorkControlRef = TSharedRef<FWorkControl, ESPMode::ThreadSafe>;

struct FSettingsResult
{
	bool bSuccess = false, bConflict = false;
	FSettings Settings;
	FString Revision, Error;
};
struct FScanResult
{
	TArray<FSource> Sources;
	FString Error;
	int32 Skipped = 0;
};
struct FPrepareResult
{
	FBreakdown Breakdown;
	FIndexData Data;
	TArray<int32> NeedsEmbedding;
	FString Error, PreviousRevision;
	int32 SourceCount = 0, Skipped = 0;
};

bool ValidateSettings(const FSettings& Settings, FString& Error);
FString ResolveEmbeddingEndpoint(const FSettings& Settings);
FSettingsResult ReadSettings(const FString& Root);
FSettingsResult WriteSettings(const FString& Root, const FSettingsEdit& Edit, const FWorkControlRef& Control);
// Filesystem only. Asset package classification is a separate bounded GT stage.
FScanResult ScanSources(const FString& ProjectDir, const FSettings& Settings, const FWorkControlRef& Control);
// Sources with Type="unreal" must have been classified or removed by the GT.
// Asset text is explicitly metadata-only; no UObject/registry calls happen here.
FPrepareResult PrepareIndex(TArray<FSource> Sources, FIndexReadResult Previous,
	const FSettings& Settings, const FWorkControlRef& Control);
}
