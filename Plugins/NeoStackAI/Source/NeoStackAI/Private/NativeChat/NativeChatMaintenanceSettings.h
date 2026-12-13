// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Misc/Attribute.h"
#include "NSAICrashReporter.h"
class SWidget;
namespace NeoStackCrashReports { class FManualReportOperation; struct FManualReportReceipt; }
struct FNeoStackManagedExtension;
struct FNeoStackIntegrationRuntimeStatus;
namespace NeoStackNativeChat
{
TSharedRef<SWidget> BuildNativeSkillsSettings();
TSharedRef<SWidget> BuildNativeIntegrationsSettings();
TSharedRef<SWidget> BuildNativeCrashesSettings();
TSharedRef<SWidget> BuildNativeAboutSettings();
struct FMaintenanceCrash { FString Id, Detail, HistoryIdentity; FText Label, Summary; bool bFullLogSent = false; };
bool ParseMaintenanceCrashes(const FString& Json, TArray<FMaintenanceCrash>& Out);
// The list owns disclosure state so recycling a Slate row does not close it.
struct FMaintenanceCrashViewState
{
 FMaintenanceCrash Record;
 TSharedPtr<const NeoStackCrashReports::FManualReportReceipt> Upload;
 bool bExpanded = false, bRetired = false, bRequestedInThisView = false;
 bool CanSend() const;
};
enum class EMaintenanceCrashHistoryState : uint8 { Ready, Missing, EmptyFile, EmptyHistory, Malformed, Unreadable, TooLarge, Cancelled };
struct FMaintenanceCrashHistory
{
	EMaintenanceCrashHistoryState State = EMaintenanceCrashHistoryState::Unreadable;
	TArray<FMaintenanceCrash> Records;
};
FMaintenanceCrashHistory ProjectMaintenanceCrashHistory(FNSAICrashHistoryRead Read);
FText DescribeMaintenanceCrashHistory(EMaintenanceCrashHistoryState State);
TSharedRef<SWidget> BuildNativeCrashHistoryEntry(const TSharedRef<FMaintenanceCrashViewState>& State,
	FSimpleDelegate OnReport, TAttribute<bool> CanReport = true, FSimpleDelegate OnDisclosureChanged = FSimpleDelegate());
// Data belongs to the list, not recycled Slate rows. Refresh keeps disclosure
// state only for the same integration identity; it never changes activation.
struct FMaintenanceIntegrationViewState
{
	FString Id, Label;
	FText Summary, WhenToEnable;
	TArray<FText> Capabilities;
	bool bExpanded = false, bShortened = false;
	bool HasDetails() const { return !WhenToEnable.IsEmpty() || !Capabilities.IsEmpty(); }
};
void UpdateNativeIntegrationDescription(FMaintenanceIntegrationViewState& State, const FNeoStackManagedExtension& Extension);
TSharedRef<SWidget> BuildNativeIntegrationEntry(const TSharedRef<FMaintenanceIntegrationViewState>& State,
	const FText& Status, const TSharedRef<SWidget>& Actions, FSimpleDelegate OnDisclosureChanged = FSimpleDelegate(),
	FSimpleDelegate OnLayoutChanged = FSimpleDelegate());
struct FNativeIntegrationControls
{
	FText Status;
	TArray<FString> PluginsToEnable;
	bool bDisabledByUser = false, bCanToggle = false, bRestartPending = false, bCanEditPluginPreferences = false;
};
FNativeIntegrationControls ProjectNativeIntegrationControls(const FNeoStackManagedExtension& Extension,
	const FNeoStackIntegrationRuntimeStatus* RuntimeStatus = nullptr);
#if WITH_DEV_AUTOMATION_TESTS
class FNativeChatBackgroundJobs;
// Same bounded file worker and native rows, with an owned path and request sink.
// A fixture can never fall through to the real report uploader.
TSharedRef<SWidget> BuildNativeCrashesSettingsForTest(const FString& HistoryPath,
	TFunction<bool(const FString&)> Request, FNativeChatBackgroundJobs& Jobs);
TSharedRef<SWidget> BuildNativeCrashesPreparationForTest(const FString& HistoryPath,
	TFunction<TSharedPtr<NeoStackCrashReports::FManualReportOperation>(const FString&, const FString&)> Prepare,
	FNativeChatBackgroundJobs& HistoryJobs,
 TFunction<TSharedPtr<const NeoStackCrashReports::FManualReportReceipt>(const FString&, const FString&)> ReceiptLookup = {});
struct FNativeSkillPreviewFixture
{
 FString Id, Label, Path;
 FString Detail, Metadata, Upstream;
 bool bConflict = false;
};
// Synthetic read-only rows. Refresh never calls the real skill installer.
TSharedRef<SWidget> BuildNativeSkillsSettingsForTest(TFunction<TArray<FNativeSkillPreviewFixture>()> Source,
 TFunction<void(const FString&, const FString&)> Action = {});
TSharedPtr<SWidget> GetNativeSkillPreviewForTest(const TSharedRef<SWidget>& Settings);
// Synthetic read-only catalog; actions are still re-admitted against its fresh
// snapshot. Test IDs are never registered with the real persistence services.
TSharedRef<SWidget> BuildNativeIntegrationsSettingsForTest(TFunction<TArray<FNeoStackManagedExtension>()> Source,
	bool bNotifyLayoutChanges = true);
#endif
}
