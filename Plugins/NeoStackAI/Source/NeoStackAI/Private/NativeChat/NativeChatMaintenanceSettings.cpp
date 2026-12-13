// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMaintenanceSettings.h"
#include "NativeChat/NativeChatLocalization.h"
#include "Internationalization/TextLocalizationManager.h"
#include "CrashReports/NativeCrashReportOperation.h"
#include "CrashReports/NativeCrashUploadReceipts.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatJson.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "Skills/NeoStackSkillRegistry.h"
#include "Skills/NeoStackSkillInstaller.h"
#include "Extensions/NeoStackExtensionProjectService.h"
#include "Extensions/NeoStackIntegrationManager.h"
#include "Extensions/NeoStackIntegrationSettings.h"
#include "NSAICrashReporter.h"
#include "NeoStackAIModule.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NativeMaintenance"
namespace NeoStackNativeChat
{
bool ParseMaintenanceCrashes(const FString& Json, TArray<FMaintenanceCrash>& Out)
{
	Out.Reset(); TArray<TSharedPtr<FJsonValue>> Values;
	if (!IsNativeJsonArgumentSafe(Json, FNSAICrashReporter::MaxHistoryReadBytes)) return false;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Values)) return false;
	// The writer retains 30 records. Imported files still have a firm bound.
	if (Values.Num() > 256) return false;
	TArray<FMaintenanceCrash> Parsed;
	for (const auto& Value : Values)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Object = Value->AsObject(); FMaintenanceCrash Row; FString Timestamp, Type, Error, Callstack;
		if (!Object || !Object->TryGetStringField(TEXT("crashId"), Row.Id) || Row.Id.IsEmpty() || Row.Id.Len() > 512) return false;
		// IDs are crash folder names, not paths or case-folded aliases. Reject
		// duplicate identities and malformed optional fields atomically.
		if (Row.Id == TEXT(".") || Row.Id == TEXT("..")) return false;
		for (TCHAR Character : Row.Id) if (Character < 32 || Character == TEXT('/') || Character == TEXT('\\') || Character == TEXT(':')) return false;
		if (Parsed.ContainsByPredicate([&](const FMaintenanceCrash& Prior) { return Prior.Id.Equals(Row.Id, ESearchCase::CaseSensitive); })) return false;
		for (const TCHAR* Field : { TEXT("timestamp"), TEXT("crashType"), TEXT("errorMessage"), TEXT("callstackSummary") })
			if (Object->HasField(Field) && !Object->HasTypedField<EJson::String>(Field)) return false;
		if (Object->HasField(TEXT("fullLogSent")) && !Object->HasTypedField<EJson::Boolean>(TEXT("fullLogSent"))) return false;
		Object->TryGetStringField(TEXT("timestamp"), Timestamp); Object->TryGetStringField(TEXT("crashType"), Type);
		Object->TryGetStringField(TEXT("errorMessage"), Error); Object->TryGetStringField(TEXT("callstackSummary"), Callstack);
		Object->TryGetBoolField(TEXT("fullLogSent"), Row.bFullLogSent);
		FDateTime Date;
		const FText DateText = FDateTime::ParseIso8601(*Timestamp, Date)
			? FText::Format(LOCTEXT("CrashDate", "{Time} UTC"), FFormatNamedArguments{{TEXT("Time"), FText::AsDateTime(Date, EDateTimeStyle::Short, EDateTimeStyle::Short, FText::GetInvariantTimeZone())}})
			: FText::FromString(Timestamp);
		const FText CrashType = Type.IsEmpty() ? LOCTEXT("CrashType", "Crash") : FText::FromString(Type);
		Row.Label = DateText.IsEmpty() ? CrashType : FText::Format(LOCTEXT("CrashLabel", "{Type}  |  {Time}"), FFormatNamedArguments{{TEXT("Type"), CrashType}, {TEXT("Time"), DateText}});
		// A one-line summary keeps addresses and file paths out of the catalog.
		// The complete saved error and stack remain unchanged in Detail.
		FString Summary = Error.TrimStartAndEnd();
		int32 End;
		if (Summary.FindChar('\n', End)) Summary.LeftInline(End);
		if ((End = Summary.Find(TEXT("[File:"))) != INDEX_NONE) Summary.LeftInline(End);
		Summary.TrimEndInline();
		if (Summary.Len() > 240) Summary = Summary.Left(237) + TEXT("...");
		Row.Summary = Summary.IsEmpty() ? LOCTEXT("MissingCrashMessage", "No error message recorded.") : FText::FromString(Summary);
		Row.Detail = Error + TEXT("\n") + Callstack; Parsed.Add(MoveTemp(Row));
	}
	Out = MoveTemp(Parsed); return true;
}

FMaintenanceCrashHistory ProjectMaintenanceCrashHistory(FNSAICrashHistoryRead Read)
{
	FMaintenanceCrashHistory Result;
	switch (Read.State)
	{
	case ENSAICrashHistoryReadState::Missing: Result.State = EMaintenanceCrashHistoryState::Missing; break;
	case ENSAICrashHistoryReadState::EmptyFile: Result.State = EMaintenanceCrashHistoryState::EmptyFile; break;
	case ENSAICrashHistoryReadState::TooLarge: Result.State = EMaintenanceCrashHistoryState::TooLarge; break;
	case ENSAICrashHistoryReadState::Cancelled: Result.State = EMaintenanceCrashHistoryState::Cancelled; break;
	case ENSAICrashHistoryReadState::Unreadable: break;
	case ENSAICrashHistoryReadState::Readable:
		Result.State = !ParseMaintenanceCrashes(Read.Json, Result.Records) ? EMaintenanceCrashHistoryState::Malformed
			: Result.Records.IsEmpty() ? EMaintenanceCrashHistoryState::EmptyHistory : EMaintenanceCrashHistoryState::Ready;
		if (Result.State == EMaintenanceCrashHistoryState::Ready)
		{
			const FString Identity = NeoStackCrashReports::CrashHistoryIdentity(Read.Json);
			for (auto& Record : Result.Records) Record.HistoryIdentity = Identity;
		}
		break;
	}
	return Result;
}

FText DescribeMaintenanceCrashHistory(EMaintenanceCrashHistoryState State)
{
	switch (State)
	{
	case EMaintenanceCrashHistoryState::Missing: return LOCTEXT("Maintenance1b420e3fc6", "No crash history file exists for this project yet.");
	case EMaintenanceCrashHistoryState::EmptyFile: return LOCTEXT("Maintenance4b93398e95", "The crash history file is empty. Refresh to retry; this does not confirm that no crashes occurred.");
	case EMaintenanceCrashHistoryState::EmptyHistory: return LOCTEXT("Maintenance2422e037f6", "Crash history was read successfully and contains no records.");
	case EMaintenanceCrashHistoryState::Malformed: return LOCTEXT("Maintenanceffad82aebc", "Crash history has an invalid format or exceeds the 256-record limit. No records can be used. Refresh to retry.");
	case EMaintenanceCrashHistoryState::Unreadable: return LOCTEXT("Maintenance159a932e4d", "Crash history could not be read. Check access to the project's Saved/AIK/crash_history.json file, then Refresh to retry.");
	case EMaintenanceCrashHistoryState::TooLarge: return LOCTEXT("Maintenance313c308c99", "Crash history exceeds the 4 MiB read limit. No records were loaded. Review the local file, then Refresh to retry.");
	case EMaintenanceCrashHistoryState::Cancelled: return LOCTEXT("Maintenance448838d678", "The crash history read did not finish. Refresh to retry.");
	default: return LOCTEXT("Maintenance6f891c27bd", "Send full log shares the saved diagnostic files for the selected crash.");
	}
}

bool FMaintenanceCrashViewState::CanSend() const
{
 return !bRetired && !Record.bFullLogSent && (!Upload || (!Upload->IsActive() && Upload->State != NeoStackCrashReports::EManualReportState::Sent));
}
namespace
{
FText UploadLabel(const NeoStackCrashReports::FManualReportReceipt& Receipt)
{
 using NeoStackCrashReports::EManualReportState;
 switch (Receipt.State)
 {
 case EManualReportState::Preparing: return LOCTEXT("UploadPreparing", "Preparing...");
 case EManualReportState::Pending: return LOCTEXT("UploadPending", "Pending");
 case EManualReportState::Sending: return LOCTEXT("UploadSending", "Sending...");
 case EManualReportState::Sent: return LOCTEXT("UploadSent", "Sent to report service");
 case EManualReportState::Failed: return LOCTEXT("UploadFailed", "Upload failed");
 default: return LOCTEXT("UploadCancelled", "Cancelled");
 }
}
}
class SNativeCrashHistoryEntry : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeCrashHistoryEntry) : _CanReport(true) {}
		SLATE_ARGUMENT(TSharedPtr<FMaintenanceCrashViewState>, State)
		SLATE_EVENT(FSimpleDelegate, OnReport)
		SLATE_EVENT(FSimpleDelegate, OnDisclosureChanged)
		SLATE_ATTRIBUTE(bool, CanReport)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		State = Args._State;
		const auto& Style = FNativeChatStyle::Get();
		auto Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6,4));
		Actions->AddSlot()[SNew(SButton).Text_Lambda([this] { return State->bExpanded ? LOCTEXT("HideCrash", "Hide details") : LOCTEXT("ShowCrash", "Show details"); })
			.ContentPadding(FMargin(8,3)).Tag("NativeSettings.Crash.Toggle")
			.OnClicked_Lambda([this, Changed = Args._OnDisclosureChanged] {
				State->bExpanded = !State->bExpanded; UpdateDetails(); Changed.ExecuteIfBound(); return FReply::Handled(); })];
		Actions->AddSlot()[SNew(SButton).Text(LOCTEXT("CopyCrash", "Copy details")).ContentPadding(FMargin(8,3))
			.ToolTipText(LOCTEXT("CopyCrashHint", "Copy the complete saved error and stack summary."))
			.OnClicked_Lambda([this] { FPlatformApplicationMisc::ClipboardCopy(*State->Record.Detail); return FReply::Handled(); })];
		ReportAction = Args._OnReport; CanReport = Args._CanReport;
		Actions->AddSlot().VAlign(VAlign_Center)[SAssignNew(ReportHost, SBox)];
		UpdateReportControl();
		ChildSlot[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(State->Record.Label).Font(Style.StrongFont)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(State->Record.Label)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)[SNew(STextBlock).Text(State->Record.Summary).Font(Style.BodyFont)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(State->Record.Summary)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)[Actions]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Details, SBox)]];
		UpdateDetails();
	}
private:
	void UpdateReportControl()
	{
		if (!ReportButton)
		{
			const TWeakPtr<SNativeCrashHistoryEntry> Weak = SharedThis(this);
			ReportHost->SetContent(SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Tag("NativeSettings.Crash.UploadStatus")
     .Font(FNativeChatStyle::Get().LabelFont).Text_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->State->Upload ? UploadLabel(*Self->State->Upload) : FText::GetEmpty(); })
     .ToolTipText_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->State->Upload ? FText::FromString(Self->State->Upload->Message) : FText::GetEmpty(); })
     .Visibility_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->State->Upload ? EVisibility::Visible : EVisibility::Collapsed; })]
    + SVerticalBox::Slot().AutoHeight()[SAssignNew(RequestedLabel, STextBlock).Tag("NativeSettings.Crash.Requested")
					.Text(LOCTEXT("ReportRequested", "Report requested")).Font(FNativeChatStyle::Get().LabelFont)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.ToolTipText(LOCTEXT("ReportRequestedHint", "A report was requested. Upload completion is not verified here."))]
				+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ReportButton, SButton).Text_Lambda([Weak] { const auto Self = Weak.Pin();
     return Self && Self->State->Upload && Self->State->Upload->State == NeoStackCrashReports::EManualReportState::Failed
      ? LOCTEXT("RetryReport", "Retry upload") : LOCTEXT("Report", "Send full log"); }).ContentPadding(FMargin(8,3))
					.Tag("NativeSettings.Crash.Report").IsEnabled_Lambda([Weak] {
						const auto Self = Weak.Pin(); return Self && Self->State->CanSend() && Self->CanReport.Get(); })
					.OnClicked_Lambda([Weak] {
						if (const auto Self = Weak.Pin(); Self && Self->State->CanSend() && Self->CanReport.Get())
						{
							const FSimpleDelegate Action = Self->ReportAction;
							Action.ExecuteIfBound();
							Self->UpdateReportControl(); Self->Wake.Request();
						}
						return FReply::Handled();
					})]);
		}
  // Retain the control through input callbacks. The small receipt may settle
  // after this panel is reopened, so visibility also follows its current state.
  const TWeakPtr<SNativeCrashHistoryEntry> Weak = SharedThis(this);
  ReportButton->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak] {
   const auto Self = Weak.Pin(); return !Self || Self->State->Record.bFullLogSent
    || (Self->State->Upload && Self->State->Upload->State == NeoStackCrashReports::EManualReportState::Sent) ? EVisibility::Collapsed : EVisibility::Visible; }));
  RequestedLabel->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak] {
   const auto Self = Weak.Pin(); return Self && Self->State->Record.bFullLogSent && !Self->State->Upload ? EVisibility::Visible : EVisibility::Collapsed; }));
	}
	void UpdateDetails()
	{
		// Collapsed rows own no text layout. A pathological imported record also
		// cannot create an unbounded layout when expanded; exact Copy remains available.
		if (!State->bExpanded) { Details->SetContent(SNullWidget::NullWidget); Wake.Request(); return; }
		constexpr int32 MaxPreviewCharacters = 16000;
		auto Body = SNew(SVerticalBox);
		if (State->Record.Detail.Len() > MaxPreviewCharacters)
			Body->AddSlot().AutoHeight().Padding(0,0,0,4)[SNew(STextBlock)
				.Text(LOCTEXT("CrashPreviewLimit", "Showing the first 16,000 characters. Copy details includes the complete saved record."))
				.AutoWrapText(true).Font(FNativeChatStyle::Get().LabelFont)];
		Body->AddSlot().AutoHeight()[SNew(SBox).MaxDesiredHeight(180)
			[SNew(SMultiLineEditableTextBox).Text(FText::FromString(State->Record.Detail.Left(MaxPreviewCharacters)))
				.IsReadOnly(true).AutoWrapText(true).Font(FNativeChatStyle::Get().CodeFont).Tag("NativeSettings.Crash.Details")]];
		Details->SetContent(SNew(SBox).Padding(FMargin(0,8,0,0))[Body]);
		Wake.Request();
	}
	TSharedPtr<FMaintenanceCrashViewState> State;
	TSharedPtr<SBox> Details, ReportHost;
	TSharedPtr<SButton> ReportButton;
	TSharedPtr<STextBlock> RequestedLabel;
	FSimpleDelegate ReportAction;
	TAttribute<bool> CanReport;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeCrashHistoryEntry(const TSharedRef<FMaintenanceCrashViewState>& State,
	FSimpleDelegate OnReport, TAttribute<bool> CanReport, FSimpleDelegate OnDisclosureChanged)
{
	return SNew(SNativeCrashHistoryEntry).State(State).OnReport(OnReport).CanReport(CanReport).OnDisclosureChanged(OnDisclosureChanged);
}

void UpdateNativeIntegrationDescription(FMaintenanceIntegrationViewState& State, const FNeoStackManagedExtension& Extension)
{
	const bool bWasExpanded = State.Id == Extension.ExtensionId && State.bExpanded;
	State = FMaintenanceIntegrationViewState(); State.Id = Extension.ExtensionId;
	State.Label = Extension.DisplayName.IsEmpty() ? Extension.ExtensionId : Extension.DisplayName;
	auto Preview = [&State](const FString& Text, int32 Limit) -> FText
	{
		if (const auto Known = FindNativeIntegrationText(Text)) return *Known;
		FString Result = Text.Left(Limit).TrimStartAndEnd();
		if (Text.Len() > Limit) { State.bShortened = true; Result += TEXT("..."); }
		return FText::FromString(Result);
	};
	// Authored user-facing metadata is authoritative. Generic runtime/plugin
	// descriptions are a fallback only when the loader has no valid metadata.
	State.Summary = Preview(Extension.UIMetadata.bHasMetadata ? Extension.UIMetadata.AgentSummary : Extension.Description, 480);
	if (State.Summary.IsEmpty()) State.Summary = LOCTEXT("NoIntegrationDescription", "No integration description is available.");
	if (Extension.UIMetadata.bHasMetadata)
	{
		State.WhenToEnable = Preview(Extension.UIMetadata.WhenToEnable, 2048);
		for (int32 Index = 0; Index < FMath::Min(Extension.UIMetadata.EnablesAgentTo.Num(), 16); ++Index)
		{
			FText Capability = Preview(Extension.UIMetadata.EnablesAgentTo[Index], 512);
			if (!Capability.IsEmpty()) State.Capabilities.Add(MoveTemp(Capability));
		}
		State.bShortened |= Extension.UIMetadata.EnablesAgentTo.Num() > 16;
	}
	State.bExpanded = bWasExpanded && State.HasDetails();
}

FNativeIntegrationControls ProjectNativeIntegrationControls(const FNeoStackManagedExtension& Extension,
	const FNeoStackIntegrationRuntimeStatus* RuntimeStatus)
{
	FNativeIntegrationControls Result;
	Result.bDisabledByUser = Extension.bHasExplicitProjectEntry;
	Result.bCanToggle = Extension.bCanToggle;
	Result.bCanEditPluginPreferences = Extension.bProjectPreferencesKnown && !Extension.bEditorProjectDirty;
	using NeoStackIntegrations::EProjectPreferenceSource;
	TArray<FString> Missing, Disabled, Candidates, EnableAfterRestart, DisableAfterRestart;
	FFormatOrderedArguments Defaults, Unsaved;
	bool bActivationPrerequisitesKnown = Extension.bProjectPreferencesKnown;
	for (const auto& Dependency : Extension.Dependencies)
	{
		if (!Dependency.bInstalled) Missing.AddUnique(Dependency.Name);
		else if (Extension.bProjectPreferencesKnown && Dependency.ProjectPreferenceSource == EProjectPreferenceSource::ExplicitReference)
		{
			if (!Dependency.bEnabledInProject) { Disabled.AddUnique(Dependency.Name); Candidates.AddUnique(Dependency.Name); }
			if (Dependency.bEnabledInProject && !Dependency.bEnabled) EnableAfterRestart.AddUnique(Dependency.Name);
			if (!Dependency.bEnabledInProject && Dependency.bEnabled) DisableAfterRestart.AddUnique(Dependency.Name);
		}
		else if (Extension.bProjectPreferencesKnown && Dependency.ProjectPreferenceSource == EProjectPreferenceSource::PluginDefault)
		{
			Defaults.Add(FText::Format(Dependency.bEnabledInProject ? LOCTEXT("PluginDefaultEnabled", "{Plugin} (enabled by default)") : LOCTEXT("PluginDefaultDisabled", "{Plugin} (not enabled by default)"), FFormatNamedArguments{{TEXT("Plugin"), FText::FromString(Dependency.Name)}}));
			// Implicit transitive/target enablement is not a saved explicit choice.
			// Don't offer a no-op action for a plugin already running under it, or
			// promise that a default rule alone establishes next-start activation.
			if (!Dependency.bEnabledInProject && !Dependency.bEnabled) Candidates.AddUnique(Dependency.Name);
			bActivationPrerequisitesKnown &= Dependency.bEnabledInProject && Dependency.bEnabled;
		}
		else bActivationPrerequisitesKnown = false;
		if (Dependency.bHasUnsavedEditorPreference)
		{
			const FText Preference = Dependency.EditorPreferenceSource == EProjectPreferenceSource::PluginDefault
				? LOCTEXT("IntegrationStatusa5e54085c4", "uses defaults") : (Dependency.bEditorPreferenceEnabled ? LOCTEXT("IntegrationStatus3ea3f9802a", "enabled") : LOCTEXT("IntegrationStatus07596f183f", "disabled"));
			Unsaved.Add(FText::Format(LOCTEXT("UnsavedPluginPreference", "{Plugin} ({Preference})"), FFormatNamedArguments{{TEXT("Plugin"), FText::FromString(Dependency.Name)}, {TEXT("Preference"), Preference}}));
		}
	}
	// Don't offer a partial setup that still cannot activate the integration.
	// Once all plugins exist, change only the currently disabled desired states.
	if (Missing.IsEmpty() && Result.bCanEditPluginPreferences) Result.PluginsToEnable = MoveTemp(Candidates);
	FFormatOrderedArguments Lines;
	Lines.Add(Extension.bActiveInSession ? LOCTEXT("IntegrationStatus26470ad46b", "Active in this session") : LOCTEXT("IntegrationStatus3f95bfb16e", "Not active in this session"));
	if (!Extension.bProjectPreferencesKnown)
	{
		Lines.Add(FText::Format(LOCTEXT("UnknownPluginPreferences", "Saved plugin preferences are unknown. {Reason}"), FFormatNamedArguments{{TEXT("Reason"), Extension.ProjectPreferencesError.IsEmpty() ? LOCTEXT("RetryProjectRead", "Refresh to retry reading the .uproject file.") : FText::FromString(Extension.ProjectPreferencesError)}}));
	}
	if (Extension.bEditorProjectDirty)
	{
		Lines.Add(LOCTEXT("IntegrationStatus683b19a860", "Unreal has unsaved project settings. Save or discard them before changing plugin preferences."));
	}
	if (Result.bDisabledByUser) Lines.Add(LOCTEXT("IntegrationStatus3a1c5abca6", "Automatic use is disabled for you in this project."));
	if (!Missing.IsEmpty()) Lines.Add(FText::Format(LOCTEXT("PluginsMissing", "Not installed: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::FromString(FString::Join(Missing, TEXT(", ")))}}));
	if (!Disabled.IsEmpty() && DisableAfterRestart.Num() != Disabled.Num())
	{
		TArray<FString> DisabledNow = Disabled;
		DisabledNow.RemoveAll([&DisableAfterRestart](const FString& Name) { return DisableAfterRestart.Contains(Name); });
		Lines.Add(FText::Format(LOCTEXT("PluginsDisabledNow", "Disabled in project: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::FromString(FString::Join(DisabledNow, TEXT(", ")))}}));
	}
	if (!Defaults.IsEmpty()) Lines.Add(FText::Format(LOCTEXT("PluginsDefaults", "Uses plugin defaults: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::Join(FText::AsCultureInvariant(TEXT(", ")), Defaults)}}));
	if (!Unsaved.IsEmpty()) Lines.Add(FText::Format(LOCTEXT("PluginsUnsaved", "Unsaved in editor: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::Join(FText::AsCultureInvariant(TEXT(", ")), Unsaved)}}));
	bool bIndependentFailure = false;
	if (RuntimeStatus)
	{
		switch (RuntimeStatus->State)
		{
		case ENeoStackIntegrationState::Unknown:
			bIndependentFailure = true;
			Lines.Add(RuntimeStatus->FailureMessage.IsEmpty() ? LOCTEXT("IntegrationStatus3523f3290a", "Integration activation has not been checked.") : FText::FromString(RuntimeStatus->FailureMessage));
			break;
		case ENeoStackIntegrationState::InvalidManifest:
		case ENeoStackIntegrationState::MigrationPending:
		case ENeoStackIntegrationState::DependencyUnavailable:
		case ENeoStackIntegrationState::ModuleUnavailable:
		case ENeoStackIntegrationState::LoadFailed:
			// These are genuine manager diagnostics, not dependency-summary text.
			// The manager is a startup snapshot, so never use its override/plugin
			// flags in place of the current settings/desired-state snapshot above.
			bIndependentFailure = true;
			if (!RuntimeStatus->FailureMessage.IsEmpty()) Lines.Add(FText::FromString(RuntimeStatus->FailureMessage));
			break;
		default: break;
		}
	}
	else if ((Extension.RuntimeState == ENeoStackExtensionState::Failed || Extension.RuntimeState == ENeoStackExtensionState::Unavailable)
		&& !Extension.StatusMessage.IsEmpty())
	{
		bIndependentFailure = true; Lines.Add(FText::FromString(Extension.StatusMessage));
	}
	if (!DisableAfterRestart.IsEmpty())
	{
		Lines.Add(FText::Format(LOCTEXT("PluginsDisableAfterRestart", "Disabled after restart: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::FromString(FString::Join(DisableAfterRestart, TEXT(", ")))}}));
		Result.bRestartPending = true;
	}
	if (Result.bDisabledByUser && Extension.bActiveInSession)
	{
		Lines.Add(LOCTEXT("IntegrationStatus61fe724cf9", "Restart the editor to stop using this integration.")); Result.bRestartPending = true;
	}
	else if (!Result.bDisabledByUser && !Extension.bActiveInSession && Missing.IsEmpty() && Disabled.IsEmpty()
		&& bActivationPrerequisitesKnown && !Extension.bEditorProjectDirty && !bIndependentFailure)
	{
		// All saved prerequisites are enabled; actual activation still belongs
		// to startup. This is also the case after clearing a manual override.
		Lines.Add(LOCTEXT("IntegrationStatus7fe3741918", "Restart the editor to activate this integration.")); Result.bRestartPending = true;
	}
	else if (!EnableAfterRestart.IsEmpty())
	{
		Lines.Add(FText::Format(LOCTEXT("PluginsEnableAfterRestart", "Enabled after restart: {Plugins}."), FFormatNamedArguments{{TEXT("Plugins"), FText::FromString(FString::Join(EnableAfterRestart, TEXT(", ")))}}));
		Result.bRestartPending = true;
	}
	Result.Status = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines);
	return Result;
}

class SNativeIntegrationEntry : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeIntegrationEntry) {} SLATE_END_ARGS()
	void Construct(const FArguments&, const TSharedRef<FMaintenanceIntegrationViewState>& InState,
		const FText& Status, const TSharedRef<SWidget>& Actions, FSimpleDelegate InChanged, FSimpleDelegate InLayoutChanged)
	{
		State = InState; Changed = InChanged; LayoutChanged = InLayoutChanged;
		const auto& D = FNativeChatDesign::Get();
		auto StatusText = Text(Status, D.HelperFont, TEXT("NativeSettings.Integration.Status"));
		StatusText->SetVisibility(Status.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		StatusText->SetColorAndOpacity(D.MutedText);
		ChildSlot[SAssignNew(Body, SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(State->Label)).Font(D.SectionFont)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(FText::FromString(State->Label))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)[Text(State->Summary, D.BodyFont, TEXT("NativeSettings.Integration.Summary"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)[StatusText]];
		// Keep the existing checked actions outside the disclosure. Its controls
		// remain available even when a long capability list is being read.
		Body->AddSlot().AutoHeight().Padding(0,6,0,0)[Actions];
		if (State->HasDetails())
		{
			const TWeakPtr<SNativeIntegrationEntry> Weak = SharedThis(this);
			FNativeDesignAction Toggle; Toggle.Label = LOCTEXT("ShowIntegrationDetails", "Capabilities and best use"); Toggle.Tag = "NativeSettings.Integration.Toggle"; Toggle.Emphasis = ENativeDesignEmphasis::Quiet;
			Toggle.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { return Weak.IsValid(); });
			Toggle.OnClicked = FOnClicked::CreateSPLambda(this, [this] { State->bExpanded = !State->bExpanded; UpdateDetails(); Changed.ExecuteIfBound(); return FReply::Handled(); });
			Body->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,4,0,0)[MakeNativeDesignAction(MoveTemp(Toggle),
				SNew(STextBlock).Font(D.HelperFont).Text_Lambda([Weak] { const auto Self = Weak.Pin(); if (!Self) return FText(); return Self->State->bExpanded ? LOCTEXT("HideIntegrationDetails", "Hide details") : LOCTEXT("ShowIntegrationDetails", "Capabilities and best use"); }))];
		}
		Body->AddSlot().AutoHeight()[SAssignNew(Details, SBox)];
		UpdateDetails();
	}
	~SNativeIntegrationEntry() { Wake.Stop(); }
	void Tick(const FGeometry& Geometry, double Time, float Delta) override
	{
		SCompoundWidget::Tick(Geometry, Time, Delta);
		const float Width = static_cast<float>(Geometry.GetLocalSize().X);
		if (Width >= 1 && !FMath::IsNearlyEqual(Width, TextWidth, 0.5f))
		{
			TextWidth = Width; Wake.Request();
			// A row can shrink after its first prepass. Merely invalidating this
			// child does not ask SListView to fill the newly available viewport.
			LayoutChanged.ExecuteIfBound();
		}
	}
private:
	TSharedRef<STextBlock> Text(const FString& Value, const FSlateFontInfo& Font, FName WidgetTag, bool bInDetails = false)
	{ return Text(FText::FromString(Value), Font, WidgetTag, bInDetails); }
	TSharedRef<STextBlock> Text(const FText& Value, const FSlateFontInfo& Font, FName WidgetTag, bool bInDetails = false)
	{
		const TWeakPtr<SNativeIntegrationEntry> Weak = SharedThis(this);
		return SNew(STextBlock).Text(Value).Font(Font).Tag(WidgetTag).AutoWrapText(false)
			.WrapTextAt_Lambda([Weak, bInDetails] { const auto Self = Weak.Pin(); return Self ? FMath::Max(1.0f, Self->TextWidth - (bInDetails ? 20.0f : 0.0f)) : 280.0f; });
	}
	void UpdateDetails()
	{
		if (!State->bExpanded || !State->HasDetails()) { Details->SetContent(SNullWidget::NullWidget); Wake.Request(); return; }
		const auto& D = FNativeChatDesign::Get();
		auto Content = SNew(SVerticalBox);
		if (!State->WhenToEnable.IsEmpty())
		{
			Content->AddSlot().AutoHeight()[Text(LOCTEXT("BestFor", "Best for"), D.SectionFont, NAME_None, true)];
			Content->AddSlot().AutoHeight().Padding(0,3,0,8)[Text(State->WhenToEnable, D.BodyFont, TEXT("NativeSettings.Integration.When"), true)];
		}
		if (!State->Capabilities.IsEmpty())
		{
			Content->AddSlot().AutoHeight().Padding(0,0,0,3)[Text(LOCTEXT("LetsAgent", "Lets the agent"), D.SectionFont, NAME_None, true)];
			for (const FText& Capability : State->Capabilities)
				Content->AddSlot().AutoHeight().Padding(0,2)[Text(FText::Format(LOCTEXT("CapabilityBullet", "• {Capability}"), FFormatNamedArguments{{TEXT("Capability"), Capability}}), D.BodyFont, TEXT("NativeSettings.Integration.Capability"), true)];
		}
		if (State->bShortened) Content->AddSlot().AutoHeight().Padding(0,6,0,0)
			[Text(LOCTEXT("ShortenedMetadata", "Some metadata was shortened for display."), D.HelperFont, NAME_None, true)];
		Details->SetContent(SNew(SBox).Padding(0,8,0,0).MaxDesiredHeight(188)
			[SNew(SScrollBox).Tag("NativeSettings.Integration.Details").AllowOverscroll(EAllowOverscroll::No)
				.ConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible)
				+ SScrollBox::Slot()[Content]]);
		Wake.Request();
	}
	TSharedPtr<FMaintenanceIntegrationViewState> State;
	TSharedPtr<SVerticalBox> Body;
	TSharedPtr<SBox> Details;
	FSimpleDelegate Changed, LayoutChanged;
	float TextWidth = 280;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeIntegrationEntry(const TSharedRef<FMaintenanceIntegrationViewState>& State,
	const FText& Status, const TSharedRef<SWidget>& Actions, FSimpleDelegate OnDisclosureChanged, FSimpleDelegate OnLayoutChanged)
{
	return SNew(SNativeIntegrationEntry, State, Status, Actions, OnDisclosureChanged, OnLayoutChanged);
}

enum class EMaintenanceKind { Skills, Integrations, Crashes, About };
struct FMaintenanceRow
{
	FString Id, Label, Detail, Path, Upstream; FText Metadata;
	TSharedPtr<FMaintenanceCrashViewState> Crash;
	TSharedPtr<FMaintenanceIntegrationViewState> Integration;
	FNativeIntegrationControls IntegrationControls;
	bool bConflict = false, bProject = false;
	// Belongs to this exact snapshot row, surviving filtering/recycling. A fresh
	// catalog row starts collapsed, so an old conflict cannot authorize a new one.
	bool bDescriptionExpanded = false, bUpdateExpanded = false;
 int32 ObservedUploadState = INDEX_NONE;
};
struct FMaintenanceSnapshot
{
	TArray<FMaintenanceRow> Rows;
	FText Status;
	bool bSuccess = true;
	bool bIncludeHistoryOutcome = false;
};
static FCriticalSection SkillOperationLock;

class SNativeMaintenanceSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeMaintenanceSettings)
#if WITH_DEV_AUTOMATION_TESTS
		: _CrashJobs(nullptr)
#endif
		{} SLATE_ARGUMENT(EMaintenanceKind, Kind)
		SLATE_ARGUMENT(TFunction<TArray<FNeoStackManagedExtension>()>, IntegrationSource)
#if WITH_DEV_AUTOMATION_TESTS
		SLATE_ARGUMENT(TOptional<bool>, NotifyIntegrationLayout)
		SLATE_ARGUMENT(TFunction<TArray<FNativeSkillPreviewFixture>()>, SkillSource)
		SLATE_ARGUMENT(TFunction<void(const FString&, const FString&)>, SkillAction)
		SLATE_ARGUMENT(TOptional<FString>, CrashHistoryPath)
		SLATE_ARGUMENT(TFunction<bool(const FString&)>, CrashRequest)
		SLATE_ARGUMENT(TFunction<TSharedPtr<NeoStackCrashReports::FManualReportOperation>(const FString&, const FString&)>, CrashPrepare)
		SLATE_ARGUMENT(FNativeChatBackgroundJobs*, CrashJobs)
  SLATE_ARGUMENT(TFunction<TSharedPtr<const NeoStackCrashReports::FManualReportReceipt>(const FString&, const FString&)>, CrashReceiptLookup)
#endif
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Kind = Args._Kind;
		IntegrationSource = Args._IntegrationSource;
#if WITH_DEV_AUTOMATION_TESTS
		bNotifyIntegrationLayout = Args._NotifyIntegrationLayout.Get(true);
		SkillSource = Args._SkillSource;
		SkillAction = Args._SkillAction;
		CrashHistoryPath = Args._CrashHistoryPath; CrashRequest = Args._CrashRequest;
		CrashJobs = Args._CrashJobs; CrashPrepare = Args._CrashPrepare; CrashReceiptLookup = Args._CrashReceiptLookup;
#endif
		if (Kind == EMaintenanceKind::Skills || Kind == EMaintenanceKind::Integrations)
		{
			const TWeakPtr<SNativeMaintenanceSettings> Weak = SharedThis(this);
			const auto& D = FNativeChatDesign::Get();
			const bool bSkills = Kind == EMaintenanceKind::Skills;
			FNativeDesignAction Reload; Reload.Label = LOCTEXT("Refresh", "Refresh"); Reload.Tag = "NativeSettings.Maintenance.Refresh";
			Reload.Emphasis = ENativeDesignEmphasis::Quiet; Reload.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bBusy; });
			Reload.OnClicked = FOnClicked::CreateSPLambda(this, [this] { LastAction = FText(); Refresh(); return FReply::Handled(); });
			FNativeDesignAction Sync; Sync.Label = LOCTEXT("Sync", "Sync skills"); Sync.Tag = "NativeSettings.Skill.Sync"; Sync.Emphasis = ENativeDesignEmphasis::Primary;
			Sync.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bBusy; });
			Sync.ToolTip = LOCTEXT("SyncHint", "Sync the current plugin skill catalog into this project's agent folders, preserving local edits.");
			Sync.OnClicked = FOnClicked::CreateSPLambda(this, [this] { LoadSkills(TEXT("sync"), FString()); return FReply::Handled(); });
			auto SyncButton = MakeNativeDesignAction(MoveTemp(Sync)); SyncButton->SetVisibility(bSkills ? EVisibility::Visible : EVisibility::Collapsed);
			HeadingWidth = MakeShared<float>(520.f);
			const auto AllocatedHeadingWidth = TAttribute<float>::CreateLambda([WidthState=HeadingWidth] { return *WidthState; });
			Heading = MakeNativeDesignHeading(bSkills ? LOCTEXT("SkillsTitle", "Skills") : LOCTEXT("IntegrationsTitle", "Integrations"),
				bSkills ? LOCTEXT("SkillsDescription", "Review the skills available to agents in this project.") : LOCTEXT("IntegrationsDescription", "Choose how agents use this project's enabled plugins."),
				bSkills ? ENativeDesignIcon::Book : ENativeDesignIcon::Puzzle, AllocatedHeadingWidth, ENativeDesignDescriptionRole::Supporting);
			Heading->SetTag("NativeSettings.Maintenance.Heading");
			ChildSlot[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Heading.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(SSearchBox).Tag("NativeSettings.Maintenance.Search")
						.HintText(bSkills ? LOCTEXT("SearchSkills", "Search skills") : LOCTEXT("SearchIntegrations", "Search integrations"))
						.OnTextChanged_Lambda([Weak](const FText& Text) { if (const auto Self = Weak.Pin()) { Self->Search = Text.ToString(); Self->Filter(); } })]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)[MakeNativeDesignAction(MoveTemp(Reload))]]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,8,0,0)[SyncButton]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(Status, STextBlock).Tag("NativeSettings.Maintenance.Status").AutoWrapText(true).Font(D.HelperFont).ColorAndOpacity(D.MutedText)]
				+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(List, SListView<TSharedPtr<FMaintenanceRow>>).ListItemsSource(&Visible).SelectionMode(ESelectionMode::None)
					.ListViewStyle(&FNativeChatStyle::Get().TranscriptList).Tag("NativeSettings.MaintenanceList").OnGenerateRow(this, &SNativeMaintenanceSettings::GenerateRow)]];
		}
		else if (Kind == EMaintenanceKind::About)
		{
			const auto& D = FNativeChatDesign::Get();
			auto UpdateAction = [this](const FText& Label, FName ActionTag, ENativeDesignEmphasis Emphasis, TFunction<void()> Action)
			{
				FNativeDesignAction Args; Args.Label = Label; Args.Tag = ActionTag; Args.Emphasis = Emphasis;
				Args.IsEnabled = TAttribute<bool>::CreateSPLambda(this, [this]
				{ const auto State = FNeoStackAIModule::GetUpdateInfo().State; return !bBusy && State != EPluginUpdateState::Checking && State != EPluginUpdateState::Downloading && State != EPluginUpdateState::Installing; });
				Args.OnClicked = FOnClicked::CreateSPLambda(this, [this, Action] { const auto KeepAlive = SharedThis(this); Action(); ShowUpdate(); ObserveUpdate(); return FReply::Handled(); });
				return MakeNativeDesignAction(MoveTemp(Args));
			};
			const auto Check = UpdateAction(LOCTEXT("Check", "Check"), "NativeSettings.Maintenance.Refresh", ENativeDesignEmphasis::Secondary,
				[] { FNeoStackAIModule::CheckForPluginUpdate(true); });
			DownloadButton = UpdateAction(LOCTEXT("DownloadUpdate", "Download"), "NativeSettings.Update.Download", ENativeDesignEmphasis::Primary,
				[] { const auto& Info = FNeoStackAIModule::GetUpdateInfo(); if (Info.State == EPluginUpdateState::UpdateAvailable && Info.bDownloadAvailable) FNeoStackAIModule::DownloadUpdate(); });
			InstallButton = UpdateAction(LOCTEXT("InstallUpdate", "Install..."), "NativeSettings.Update.Install", ENativeDesignEmphasis::Primary,
				[] { if (FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Downloaded) FNeoStackAIModule::InstallUpdate(); });
			DownloadButton->SetVisibility(EVisibility::Collapsed); InstallButton->SetVisibility(EVisibility::Collapsed);
			const auto UpdateRow = MakeNativeDesignSettingRow(LOCTEXT("AvailableUpdate", "Available update"), LOCTEXT("AvailableUpdateDescription", "Download, then install when ready."),
						SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[DownloadButton.ToSharedRef()] + SVerticalBox::Slot().AutoHeight()[InstallButton.ToSharedRef()], ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal);
			UpdateRow->SetVisibility(TAttribute<EVisibility>::CreateSPLambda(this, [this]
			{ return DownloadButton->GetVisibility().IsVisible() || InstallButton->GetVisibility().IsVisible() ? EVisibility::Visible : EVisibility::Collapsed; }));
			ChildSlot[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("AboutTitle", "About and updates"))]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,0)[MakeNativeDesignGroup({
					MakeNativeDesignSettingRow(LOCTEXT("InstalledVersion", "Installed version"), LOCTEXT("InstalledDescription", "NeoStack in this editor."),
						SNew(STextBlock).Text(FText::FromString(FNeoStackAIModule::GetCurrentPluginVersion())).Font(D.BodyFont), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
					MakeNativeDesignSettingRow(LOCTEXT("UpdateState", "Update status"), LOCTEXT("UpdateStateDescription", "Latest check and download progress."),
						MakeNativeDesignStatusChip(SAssignNew(Status, STextBlock).Tag("NativeSettings.Maintenance.Status").Font(D.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis),
							TAttribute<ENativeDesignIcon>::CreateLambda([] { const auto& Info = FNeoStackAIModule::GetUpdateInfo();
								return Info.State == EPluginUpdateState::Failed ? ENativeDesignIcon::Warning :
									Info.State == EPluginUpdateState::Downloaded || (Info.State == EPluginUpdateState::None && Info.bChecked) ? ENativeDesignIcon::Check : ENativeDesignIcon::Info; })), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
					UpdateRow,
					MakeNativeDesignSettingRow(LOCTEXT("CheckUpdate", "Check for updates"), LOCTEXT("CheckUpdateDescription", "Refresh available releases."), Check, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal)
				})]
				+ SVerticalBox::Slot().AutoHeight().Padding(0,16,0,0)[MakeNativeDesignDetails(
					SNew(STextBlock).Tag("NativeSettings.Update.DetailsText").Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true)
					.Text_Lambda([this] { return FText::Format(LOCTEXT("DownloadDisclosure", "{Details}\n\nYou can keep working during download. Installing asks for confirmation and closes Unreal."), FFormatNamedArguments{{TEXT("Details"), UpdateDetails}}); }), "NativeSettings.Update.Details")]];
		}
		else
		{
		ChildSlot[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1)[SNew(SSearchBox)
			.OnTextChanged_Lambda([this](const FText& Text) { Search = Text.ToString(); Filter(); })]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)[SNew(SButton).Tag("NativeSettings.Maintenance.Refresh").Text(LOCTEXT("Refresh", "Refresh"))
			.IsEnabled_Lambda([this] { return !bBusy; }).OnClicked_Lambda([this] { LastAction = FText(); Refresh(); return FReply::Handled(); })]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,6)[SAssignNew(Status, STextBlock).Tag("NativeSettings.Maintenance.Status").AutoWrapText(true).Font(FNativeChatStyle::Get().LabelFont)]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0,0,0,6)[SAssignNew(CancelReportButton, SButton)
			.Tag("NativeSettings.Crash.CancelPreparation").Text(LOCTEXT("CancelReportPreparation", "Cancel preparation"))
			.Visibility(EVisibility::Collapsed).ContentPadding(FMargin(8,3))
			.OnClicked_Lambda([Weak = TWeakPtr<SNativeMaintenanceSettings>(SharedThis(this))] {
				if (auto Self = Weak.Pin(); Self && Self->CrashPreparation)
				{ Self->CrashPreparation->Cancel(); Self->PollCrashPreparation(); }
				return FReply::Handled(); })]
		+ SVerticalBox::Slot().FillHeight(1)
			[SAssignNew(List, SListView<TSharedPtr<FMaintenanceRow>>).ListItemsSource(&Visible).SelectionMode(ESelectionMode::None)
			.ListViewStyle(&FNativeChatStyle::Get().TranscriptList)
			.Tag("NativeSettings.MaintenanceList").OnGenerateRow(this, &SNativeMaintenanceSettings::GenerateRow)]];
		}
		Refresh();
		if (Kind == EMaintenanceKind::Integrations) FTextLocalizationManager::Get().OnTextRevisionChangedEvent.AddSP(this, &SNativeMaintenanceSettings::Filter);
	}
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		const float AllocatedWidth=static_cast<float>(Geometry.GetLocalSize().X);
		const float LayoutScale=Geometry.GetAccumulatedLayoutTransform().GetScale();
		if(Heading && HeadingWidth && !bMeasuringHeading && FMath::IsFinite(AllocatedWidth) && AllocatedWidth>0.f
			&& (!FMath::IsNearlyEqual(*HeadingWidth,AllocatedWidth,.01f) || !FMath::IsNearlyEqual(HeadingScale,LayoutScale,.001f)))
		{
			TGuardValue<bool> Guard(bMeasuringHeading,true);
			*HeadingWidth=AllocatedWidth; HeadingScale=LayoutScale;
			// The page fills its parent's allocation. Its vertical box reads this
			// auto-height slot before allocating the remaining height to the list.
			// Measure only the fixed heading subtree, never the virtualized rows.
			const auto CurrentHeading=Heading;
			CurrentHeading->MarkPrepassAsDirty(); CurrentHeading->SlatePrepass(LayoutScale);
		}
		SCompoundWidget::OnArrangeChildren(Geometry,Arranged);
	}
	~SNativeMaintenanceSettings()
	{
		FTextLocalizationManager::Get().OnTextRevisionChangedEvent.RemoveAll(this);
		if (CrashPreparation) CrashPreparation->Cancel();
		RetireCrashActions(); CloseSkillPreview();
		Scope.Cancel(); Wake.Stop();
		if (auto Timer = WorkTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		if (auto Timer = UpdateTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
	}
#if WITH_DEV_AUTOMATION_TESTS
	TSharedPtr<SWidget> GetSkillPreviewForTest() const { return SkillPreview; }
#endif
private:
	TSharedPtr<SWidget> Heading;
	TSharedPtr<float> HeadingWidth;
	mutable float HeadingScale=0.f;
	mutable bool bMeasuringHeading=false;
	void CloseSkillPreview()
	{
		if (SkillPreview) StopNativeInlineFilePreview(SkillPreview.ToSharedRef());
		if (auto Host = SkillPreviewHost.Pin()) Host->SetContent(SNullWidget::NullWidget);
		SkillPreview.Reset(); SkillPreviewHost.Reset(); PreviewRow.Reset();
	}
	void AttachSkillPreview(const TSharedRef<SBox>& Host)
	{
		if (auto Previous = SkillPreviewHost.Pin(); Previous && Previous != Host) Previous->SetContent(SNullWidget::NullWidget);
		SkillPreviewHost = Host;
		Host->SetContent(SNew(SBox).HeightOverride(240)[SkillPreview.ToSharedRef()]);
	}
	void ToggleSkillPreview(const TSharedPtr<FMaintenanceRow>& Row, const TSharedRef<SBox>& Host)
	{
		// A retained row/button from before refresh cannot inspect a stale path.
		if (bBusy || !Rows.Contains(Row) || !Visible.Contains(Row) || Row->Path.IsEmpty()) return;
		const bool bClose = PreviewRow.Pin() == Row;
		CloseSkillPreview();
		if (!bClose)
		{
			PreviewRow = Row;
			SkillPreview = BuildNativeInlineFilePreview(Row->Path);
			AttachSkillPreview(Host);
		}
		List->RequestListRefresh(); Wake.Request();
	}
	void SetStatus(const FString& Text) { Status->SetText(FText::FromString(Text.Left(600))); Status->SetToolTipText(FText::FromString(Text)); Wake.Request(); }
	void SetStatus(const FText& Text) { Status->SetText(Text); Status->SetToolTipText(Text); Wake.Request(); }
	void Filter()
	{
		Visible.Reset();
		for (const auto& Row : Rows)
		{
			bool bMatches = Search.IsEmpty() || Row->Label.Contains(Search) || Row->Detail.Contains(Search) || Row->Metadata.ToString().Contains(Search);
			if (!bMatches && Row->Integration)
				bMatches = Row->Integration->Summary.ToString().Contains(Search) || Row->Integration->WhenToEnable.ToString().Contains(Search) || Row->Integration->Capabilities.ContainsByPredicate([this](const FText& Value) { return Value.ToString().Contains(Search); });
			if (bMatches) Visible.Add(Row);
		}
		if (SkillPreview && !Visible.Contains(PreviewRow.Pin())) CloseSkillPreview();
		List->RequestListRefresh(); Wake.Request();
	}
	void Refresh()
	{
		if (Kind == EMaintenanceKind::Skills) { LoadSkills(FString(), FString()); return; }
		if (Kind == EMaintenanceKind::Crashes) { LoadCrashes(); return; }
		if (Kind == EMaintenanceKind::About) { ShowUpdate(); if (FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Checking || FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Downloading) ObserveUpdate(); return; }
		TMap<FString, TSharedPtr<FMaintenanceIntegrationViewState>> PriorIntegrationStates;
		for (const auto& Row : Rows) if (Row->Integration) PriorIntegrationStates.Add(Row->Id, Row->Integration);
		Rows.Reset();
		if (Kind == EMaintenanceKind::Integrations)
		{
			for (const auto& Extension : ReadIntegrations())
			{
				auto Row = MakeShared<FMaintenanceRow>(); Row->Id = Extension.ExtensionId; Row->Label = Extension.DisplayName;
				Row->Integration = PriorIntegrationStates.FindRef(Row->Id);
				if (!Row->Integration) Row->Integration = MakeShared<FMaintenanceIntegrationViewState>();
				UpdateNativeIntegrationDescription(*Row->Integration, Extension);
				Row->Detail = Row->Integration->Summary.ToString();
				Row->IntegrationControls = ProjectNativeIntegrationControls(Extension, FNeoStackIntegrationManager::Get().FindStatus(Row->Id));
				Row->Metadata = Row->IntegrationControls.Status;
				Rows.Add(Row);
			}
			SetStatus(LOCTEXT("Maintenance8f0ab08cf2", "Integrations use your project's enabled Unreal plugins. Saved changes may need an editor restart."));
		}
		Filter();
	}
	TArray<FNeoStackManagedExtension> ReadIntegrations() const
	{
		return IntegrationSource ? IntegrationSource() : FNeoStackExtensionProjectService::GetManagedExtensions();
	}
	void ApplyIntegrationAction(const FString& Id, bool bEnablePlugins, bool bDisableAutomaticUse)
	{
		if (bBusy) return;
		const auto Current = ReadIntegrations();
		const auto* Extension = Current.FindByPredicate([&Id](const FNeoStackManagedExtension& Item) { return Item.ExtensionId == Id; });
		if (!Extension) { Refresh(); SetStatus(LOCTEXT("Maintenancefab347727d", "This integration is no longer available. The list has been refreshed.")); return; }
		const auto Controls = ProjectNativeIntegrationControls(*Extension, FNeoStackIntegrationManager::Get().FindStatus(Id));
		FString Error; bool bSaved = false;
		if (bEnablePlugins)
		{
			if (!Controls.bCanEditPluginPreferences)
			{
				Refresh(); SetStatus(FText::Format(LOCTEXT("PreferencesUnchanged", "Plugin preferences were not changed. {Reason}"), FFormatNamedArguments{{TEXT("Reason"), Controls.Status}})); return;
			}
			if (Controls.PluginsToEnable.IsEmpty())
			{
				Refresh(); SetStatus(FText::Format(LOCTEXT("PluginsUnchanged", "No plugin settings changed. {Reason}"), FFormatNamedArguments{{TEXT("Reason"), Controls.Status}})); return;
			}
			bSaved = FNeoStackExtensionProjectService::SetProjectExtensionsEnabled(Controls.PluginsToEnable, true, Error);
		}
		else
		{
			if (!Controls.bCanToggle || Controls.bDisabledByUser == bDisableAutomaticUse)
			{
				Refresh(); SetStatus(FText::Format(LOCTEXT("IntegrationsUnchanged", "No integration settings changed. {Reason}"), FFormatNamedArguments{{TEXT("Reason"), Controls.Status}})); return;
			}
			bSaved = FNeoStackIntegrationManager::Get().SetManualOverride(Id, bDisableAutomaticUse, &Error);
		}
		Refresh();
		if (!bSaved) { SetStatus(Error.IsEmpty() ? LOCTEXT("Maintenance82aa09a623", "The integration change could not be saved.") : FText::FromString(Error)); return; }
		const auto* Row = Rows.FindByPredicate([&Id](const auto& Item) { return Item->Id == Id; });
		SetStatus(Row && (*Row)->IntegrationControls.bRestartPending ? LOCTEXT("Maintenance27e919b642", "Settings saved. Restart is pending; see the integration status below.") : LOCTEXT("Maintenancef133b2924e", "Settings saved."));
	}
	void RetireCrashActions()
	{
		for (const auto& Row : Rows) if (Row->Crash) Row->Crash->bRetired = true;
	}
	void LoadCrashes()
	{
		if (bBusy) return;
		bBusy = true; RetireCrashActions(); SetStatus(LOCTEXT("Maintenance32920c121f", "Reading crash history..."));
		FString Path = FNSAICrashReporter::Get().GetCrashHistoryFilePath();
		FNativeChatBackgroundJobs* Jobs = &GetBackgroundJobs();
#if WITH_DEV_AUTOMATION_TESTS
		if (CrashHistoryPath.IsSet()) { Path = CrashHistoryPath.GetValue(); Jobs = CrashJobs; }
#endif
		if (!Jobs) { bBusy = false; SetStatus(LOCTEXT("Maintenance64e3ea445e", "Crash history worker is unavailable. Refresh to retry.")); return; }
		Future = Jobs->Submit<FMaintenanceSnapshot>(Scope,
			[Path = MoveTemp(Path)](const FBackgroundJobCancellation& Cancel)
			{
				FMaintenanceSnapshot Snapshot;
				auto Read = FNSAICrashReporter::ReadCrashHistoryFile(Path, [&Cancel] { return Cancel.IsCancelled(); });
				if (Cancel.IsCancelled()) return Snapshot;
				auto History = ProjectMaintenanceCrashHistory(MoveTemp(Read));
    const auto StoredUploads = NeoStackCrashReports::ReadUploadReceipts(Path, [&] { return Cancel.IsCancelled(); });
				Snapshot.Status = DescribeMaintenanceCrashHistory(History.State);
				Snapshot.bIncludeHistoryOutcome = History.State != EMaintenanceCrashHistoryState::Ready;
				for (auto& Crash : History.Records)
				{
					if (Cancel.IsCancelled()) return FMaintenanceSnapshot();
					auto& Row = Snapshot.Rows.AddDefaulted_GetRef(); Row.Id = Crash.Id; Row.Label = Crash.Label.ToString(); Row.Detail = Crash.Detail;
					Row.Crash = MakeShared<FMaintenanceCrashViewState>(); Row.Crash->Record = MoveTemp(Crash);
     for (const auto& Stored : StoredUploads.Records)
      if (Stored.CrashId.Equals(Row.Crash->Record.Id, ESearchCase::CaseSensitive) && Stored.HistoryIdentity.Equals(Row.Crash->Record.HistoryIdentity, ESearchCase::CaseSensitive))
      { Row.Crash->Upload = MakeShared<NeoStackCrashReports::FManualReportReceipt>(Stored.Receipt); break; }
				}
				// An error is still a complete read outcome. Replace the old list with
				// no actionable rows rather than silently retaining stale report buttons.
				return Snapshot;
			});
		ObserveWork();
	}
	bool CanRequestCrash(const TSharedPtr<FMaintenanceRow>& Row) const
	{
		return !bBusy && Row && Row->Crash && Row->Crash->CanSend()
			&& Rows.Contains(Row) && Visible.Contains(Row) && Row->Id.Equals(Row->Crash->Record.Id, ESearchCase::CaseSensitive);
	}
	void RequestCrash(const TSharedPtr<FMaintenanceRow>& Row)
	{
		if (!CanRequestCrash(Row)) return;
		// Retire before admission: retained/reentrant buttons cannot queue twice.
		Row->Crash->bRetired = true;
#if WITH_DEV_AUTOMATION_TESTS
		if (CrashHistoryPath.IsSet())
		{
			if (CrashPrepare) CrashPreparation = CrashPrepare(Row->Id, Row->Crash->Record.HistoryIdentity);
			else
			{
				const bool bRequested = CrashRequest && CrashRequest(Row->Id);
				Row->Crash->Record.bFullLogSent = Row->Crash->bRequestedInThisView = bRequested;
				LastAction = bRequested ? LOCTEXT("Maintenanced7e2c13999", "Report requested. Upload completion is not verified.")
					: LOCTEXT("Maintenancea1b5e3efe0", "The report request was not accepted. Refresh to retry.");
				Refresh(); return;
			}
		}
		else
#endif
			CrashPreparation = FNSAICrashReporter::Get().PrepareManualCrash(Row->Id, Row->Crash->Record.HistoryIdentity);
		if (!CrashPreparation)
		{ LastAction = LOCTEXT("Maintenance4e47d83f3f", "Report preparation is unavailable. Refresh to retry."); Refresh(); return; }
		CrashPreparationRow = Row;
		bBusy = true; LastAction = FText();
		SetStatus(CrashPreparation->GetReceipt().Message);
		CancelReportButton->SetVisibility(CrashPreparation->GetReceipt().IsPending()
			? EVisibility::Visible : EVisibility::Collapsed);
		ObserveWork();
	}

 TSharedPtr<const NeoStackCrashReports::FManualReportReceipt> LookupCrashReceipt(const FMaintenanceCrash& Record) const
 {
#if WITH_DEV_AUTOMATION_TESTS
  if (CrashHistoryPath.IsSet()) return CrashReceiptLookup ? CrashReceiptLookup(Record.Id, Record.HistoryIdentity) : nullptr;
#endif
  return FNSAICrashReporter::Get().GetManualCrashReceipt(Record.Id, Record.HistoryIdentity);
 }
 bool PollCrashPreparation()
 {
  if (!CrashPreparation) return false;
  const auto Row = CrashPreparationRow.Pin();
  // Admission needs the exact current visible owner row. Filtering/closing
  // before admission cancels, while an already admitted request is service-owned.
  const bool Current = Row && Row->Crash && Rows.Contains(Row) && Visible.Contains(Row)
   && Row->Id.Equals(Row->Crash->Record.Id, ESearchCase::CaseSensitive);
  if (!Current) CrashPreparation->Cancel(); else CrashPreparation->Poll();
  const auto Receipt = CrashPreparation->GetReceipt();
  if (Current)
  {
   Row->Crash->Upload = LookupCrashReceipt(Row->Crash->Record);
   SetStatus(Receipt.Message);
  }
  CancelReportButton->SetVisibility(Receipt.IsPending() ? EVisibility::Visible : EVisibility::Collapsed);
  if (Receipt.IsActive()) return true;
  if (Current) LastAction = FText::FromString(Receipt.Message);
  CrashPreparation.Reset(); CrashPreparationRow.Reset(); CancelReportButton->SetVisibility(EVisibility::Collapsed);
  bBusy = false; Refresh(); return true;
 }
 bool ObserveCachedUploads()
 {
  bool Active = false, Changed = false;
  for (const auto& Row : Rows) if (Row->Crash && Row->Crash->Upload)
  {
   const int32 State = static_cast<int32>(Row->Crash->Upload->State);
   if (Row->ObservedUploadState != State) { Row->ObservedUploadState = State; Changed = true; }
   Active |= Row->Crash->Upload->IsActive();
  }
  if (Changed) { List->RequestListRefresh(); Wake.Request(); }
  return Active;
 }

	void LoadSkills(const FString& Operation, const FString& Id)
	{
		if (bBusy) return;
		CloseSkillPreview();
#if WITH_DEV_AUTOMATION_TESTS
		if (SkillSource)
		{
			if (SkillAction && !Operation.IsEmpty()) SkillAction(Operation, Id);
			Rows.Reset();
			for (auto& Fixture : SkillSource())
			{
				auto Row = MakeShared<FMaintenanceRow>(); Row->Id = MoveTemp(Fixture.Id);
				Row->Label = MoveTemp(Fixture.Label); Row->Path = MoveTemp(Fixture.Path);
				Row->Detail = MoveTemp(Fixture.Detail); Row->Metadata = FText::FromString(MoveTemp(Fixture.Metadata)); Row->Upstream = MoveTemp(Fixture.Upstream); Row->bConflict = Fixture.bConflict;
				Rows.Add(MoveTemp(Row));
			}
			Filter(); SetStatus(LOCTEXT("Maintenance9d33ea2e58", "Read-only skill preview fixture.")); return;
		}
#endif
		bBusy = true; SetStatus(Operation.IsEmpty() ? LOCTEXT("Maintenancea25b9ae052", "Reading skills...") : LOCTEXT("Maintenance34e3a9df29", "Updating skills..."));
		Future = GetBackgroundJobs().Submit<FMaintenanceSnapshot>(Scope,
			[Operation, Id](const FBackgroundJobCancellation& Cancel)
			{
				FMaintenanceSnapshot Snapshot; FScopeLock Guard(&SkillOperationLock);
				if (Cancel.IsCancelled()) return Snapshot;
				if (Operation == TEXT("sync"))
				{
					const auto Report = FNeoStackSkillInstaller::SyncProject();
					Snapshot.Status = FText::Format(LOCTEXT("SkillSyncCounts", "Installed {Installed}, updated {Updated}, conflicts {Conflicts}."), FFormatNamedArguments{{TEXT("Installed"), Report.Installed}, {TEXT("Updated"), Report.Updated}, {TEXT("Conflicts"), Report.Conflicts}});
					for (const FString& Error : Report.Errors) Snapshot.Status = FText::Format(LOCTEXT("SkillSyncError", "{Status}\n{Error}"), FFormatNamedArguments{{TEXT("Status"), Snapshot.Status}, {TEXT("Error"), FText::FromString(Error)}});
				}
				else if (!Operation.IsEmpty()) Snapshot.Status = FNeoStackSkillInstaller::ResolveConflict(Id, Operation)
					? LOCTEXT("Maintenance93875a34b1", "Conflict resolved.") : LOCTEXT("Maintenance0c9d789df0", "Conflict could not be resolved. Refresh and review the files.");
				if (Cancel.IsCancelled()) return Snapshot;
				for (const auto& Skill : FNeoStackSkillInstaller::GetStatus())
				{
					auto& Row = Snapshot.Rows.AddDefaulted_GetRef(); Row.Id = Skill.Name; Row.Label = Skill.Name;
					Row.Detail = Skill.Description;
					Row.Metadata = Skill.bUserEdited ? FText::Format(LOCTEXT("LocallyEditedSkill", "{Source} - locally edited"), FFormatNamedArguments{{TEXT("Source"), FText::FromString(Skill.SourceDisplayName)}}) : FText::FromString(Skill.SourceDisplayName);
					Row.bConflict = Skill.bConflictPending; Row.Upstream = Skill.ConflictNewPath;
					if (!Skill.InstalledPaths.IsEmpty()) Row.Path = Skill.InstalledPaths[0];
				}
				if (Cancel.IsCancelled()) return Snapshot;
				for (const auto& Skill : FNeoStackSkillInstaller::GetProjectSkills())
				{
					auto& Row = Snapshot.Rows.AddDefaulted_GetRef(); Row.Id = Skill.FolderName; Row.Label = Skill.Name; Row.bProject = true;
					Row.Detail = Skill.Description; Row.Metadata = LOCTEXT("ProjectSkill", "Project skill");
					if (!Skill.ParseError.IsEmpty()) Row.Metadata = FText::Format(LOCTEXT("SkillMetadataError", "{Metadata}\n{Error}"), FFormatNamedArguments{{TEXT("Metadata"), Row.Metadata}, {TEXT("Error"), FText::FromString(Skill.ParseError)}});
					if (!Skill.Paths.IsEmpty()) Row.Path = Skill.Paths[0];
				}
				if (Snapshot.Status.IsEmpty()) Snapshot.Status = LOCTEXT("Maintenance259bdb3ace", "Preview a local skill here or open its file. Sync preserves local edits and exposes update conflicts.");
				return Snapshot;
			});
		ObserveWork();
	}
	void ObserveWork()
	{
		if (!WorkTimer.IsValid()) WorkTimer = RegisterActiveTimer(0.05f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeMaintenanceSettings::PollWork));
	}
	EActiveTimerReturnType PollWork(double, float)
	{
		if (PollCrashPreparation()) return EActiveTimerReturnType::Continue;
		const double BudgetEnd = FPlatformTime::Seconds() + 0.002;
		int32 WorkCount = 0;
		while (!RetiredRows.IsEmpty() && WorkCount++ < 128 && FPlatformTime::Seconds() < BudgetEnd)
			RetiredRows.Pop(EAllowShrinking::No);
		if (!RetiredRows.IsEmpty()) return EActiveTimerReturnType::Continue;
		if (PendingSnapshot.IsSet())
		{
			auto& Snapshot = PendingSnapshot.GetValue(); WorkCount = 0;
			while (InstallIndex < Snapshot.Rows.Num() && WorkCount++ < 128 && FPlatformTime::Seconds() < BudgetEnd)
			{
				auto Next = MakeShared<FMaintenanceRow>(MoveTemp(Snapshot.Rows[InstallIndex++]));
				if (Next->Crash)
    {
     if (const auto Cached = LookupCrashReceipt(Next->Crash->Record)) Next->Crash->Upload = Cached;
					// Request admission is known even if older-format history persistence
					// fails. Keep that fact for the identical record in this view.
					for (const auto& Prior : Rows)
						if (Prior->Crash && Prior->Crash->bRequestedInThisView && Prior->Id.Equals(Next->Id, ESearchCase::CaseSensitive)
							&& Prior->Label.Equals(Next->Label, ESearchCase::CaseSensitive) && Prior->Detail.Equals(Next->Detail, ESearchCase::CaseSensitive))
						{ Next->Crash->bRequestedInThisView = true; Next->Crash->Record.bFullLogSent = true; break; }
				}
				InstalledRows.Add(MoveTemp(Next));
			}
			if (InstallIndex < Snapshot.Rows.Num()) return EActiveTimerReturnType::Continue;
			Swap(RetiredRows, Rows); Rows = MoveTemp(InstalledRows);
			FText Message = MoveTemp(Snapshot.Status);
			const bool bIncludeHistoryOutcome = Snapshot.bIncludeHistoryOutcome; PendingSnapshot.Reset();
			if (Kind == EMaintenanceKind::Crashes && !LastAction.IsEmpty())
				Message = bIncludeHistoryOutcome ? FText::Format(LOCTEXT("HistoryWithAction", "{Action}\n{History}"), FFormatNamedArguments{{TEXT("Action"), LastAction}, {TEXT("History"), Message}}) : LastAction;
			bBusy = false; Filter(); SetStatus(Message);
			// Retire the previous snapshot in the same bounded batches. The table
			// sees only a complete new list and retains its virtualized row count.
			return EActiveTimerReturnType::Continue;
		}
		if (Future.IsValid() && !Future.IsReady()) return EActiveTimerReturnType::Continue;
		bBusy = false;
		if (!Future.IsValid()) { if (ObserveCachedUploads()) return EActiveTimerReturnType::Continue; WorkTimer.Reset(); return EActiveTimerReturnType::Stop; }
		auto Result = Future.Consume();
		if (!Result.IsSet())
		{
			if (Kind != EMaintenanceKind::Crashes) { WorkTimer.Reset(); SetStatus(LOCTEXT("Maintenance6b42bd8dd1", "This background read could not finish. Refresh to retry.")); return EActiveTimerReturnType::Stop; }
			Result.Emplace(); Result->Status = DescribeMaintenanceCrashHistory(EMaintenanceCrashHistoryState::Cancelled); Result->bIncludeHistoryOutcome = true;
		}
		if (Result.GetValue().bSuccess)
		{
			PendingSnapshot = MoveTemp(Result); InstallIndex = 0; bBusy = true;
			SetStatus(FText::Format(LOCTEXT("PreparingRecordCount", "Preparing {Count} records..."), FFormatNamedArguments{{TEXT("Count"), PendingSnapshot.GetValue().Rows.Num()}}));
			// Keep the currently executing timer registered through installation.
			// ObserveWork must not create a second timer while this one continues.
			return EActiveTimerReturnType::Continue;
		}
		FText Message = MoveTemp(Result.GetValue().Status);
		if (Kind == EMaintenanceKind::Crashes && !LastAction.IsEmpty()) Message = LastAction;
		WorkTimer.Reset(); SetStatus(Message); return EActiveTimerReturnType::Stop;
	}
	TSharedRef<SWidget> Button(const FText& Label, TFunction<void()> Action, FName WidgetTag = NAME_None,
		ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Quiet)
	{
		FNativeDesignAction A; A.Label = Label; A.Tag = WidgetTag; A.Emphasis = Emphasis;
		const TWeakPtr<SNativeMaintenanceSettings> Weak = SharedThis(this);
		A.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bBusy; });
		A.OnClicked = FOnClicked::CreateSPLambda(this, [Action=MoveTemp(Action)] { Action(); return FReply::Handled(); });
		return MakeNativeDesignAction(MoveTemp(A));
	}
	bool CurrentSkillRow(const TSharedPtr<FMaintenanceRow>& Row) const
	{ return Kind == EMaintenanceKind::Skills && Row && !bBusy && Rows.Contains(Row) && Visible.Contains(Row); }
	TSharedRef<ITableRow> GenerateSkillRow(const TSharedPtr<FMaintenanceRow>& Row, const TSharedRef<STableViewBase>& Owner)
	{
		const auto& D = FNativeChatDesign::Get();
		const TWeakPtr<SNativeMaintenanceSettings> Weak = SharedThis(this);
		const TWeakPtr<FMaintenanceRow> WeakRow = Row;
		FString Description = Row->Detail.Left(1200);
		if (!Description.IsEmpty() && uint32(Description[Description.Len()-1]) >= 0xd800 && uint32(Description[Description.Len()-1]) <= 0xdbff) Description.LeftChopInline(1);
		FString Excerpt = Description.Left(180); int32 Sentence = Excerpt.Find(TEXT(". "));
		if (Sentence != INDEX_NONE) Excerpt.LeftInline(Sentence+1);
		if (!Excerpt.IsEmpty() && uint32(Excerpt[Excerpt.Len()-1]) >= 0xd800 && uint32(Excerpt[Excerpt.Len()-1]) <= 0xdbff) Excerpt.LeftChopInline(1);
		const bool bMore = Row->Detail.Len() > Excerpt.Len();
		if (bMore) Excerpt = Excerpt.TrimEnd() + TEXT(" …");
		FText DisplayDescription = FText::FromString(Description);
		if (Row->Detail.Len() > 1200) DisplayDescription = FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{DisplayDescription, Row->Path.IsEmpty()
			? LOCTEXT("MissingSkillFile", "Description preview limited to 1,200 characters. No local skill file is available; refresh after installing the skill.")
			: LOCTEXT("SkillDescriptionLimit", "Description preview limited to 1,200 characters. Use Preview or Open file to read the full skill.")});
		auto Body = SNew(SVerticalBox);
		auto MakeAction = [Weak, WeakRow](FText Label, FName ActionTag, TFunction<void(SNativeMaintenanceSettings&, const TSharedPtr<FMaintenanceRow>&)> Invoke,
			ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Quiet, ENativeDesignIcon Icon = ENativeDesignIcon::None)
		{
			FNativeDesignAction A; A.Label = MoveTemp(Label); A.Tag = ActionTag; A.Emphasis = Emphasis; A.Icon = Icon;
			A.IsEnabled = TAttribute<bool>::CreateLambda([Weak, WeakRow] { const auto Self = Weak.Pin(); return Self && !Self->bBusy && WeakRow.IsValid(); });
			A.OnClicked = FOnClicked::CreateLambda([Weak, WeakRow, Invoke=MoveTemp(Invoke)]
			{ const auto Self = Weak.Pin(); const auto Current = WeakRow.Pin(); if (Self && Self->CurrentSkillRow(Current)) Invoke(*Self, Current); return FReply::Handled(); });
			return A;
		};
		Body->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Row->Label)).Font(D.SectionFont)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(FText::FromString(Row->Label))];
		Body->AddSlot().AutoHeight().Padding(0,3,0,0)[SNew(STextBlock).Tag("NativeSettings.Skill.Description").Font(D.BodyFont).AutoWrapText(true)
			.Visibility(Row->Detail.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.Text_Lambda([Weak, WeakRow, DisplayDescription, Excerpt] { const auto Self=Weak.Pin(); const auto Current=WeakRow.Pin(); return Self && Current ? (Current->bDescriptionExpanded ? DisplayDescription : FText::FromString(Excerpt)) : FText(); })];
		if (bMore)
		{
			const FText MoreLabel = Row->Detail.Len()>1200 ? LOCTEXT("MoreSkillDescription", "More description") : LOCTEXT("FullSkillDescription", "Full description");
			auto A=MakeAction(MoreLabel, "NativeSettings.Skill.DescriptionToggle", [](SNativeMaintenanceSettings& Self, const TSharedPtr<FMaintenanceRow>& Current)
			{ Current->bDescriptionExpanded=!Current->bDescriptionExpanded; Self.List->RequestListRefresh(); Self.Wake.Request(); });
			const auto Label = TAttribute<FText>::CreateLambda([Weak, WeakRow, MoreLabel] { const auto Self=Weak.Pin(); const auto Current=WeakRow.Pin(); return !Self || !Current ? FText() : Current->bDescriptionExpanded ? LOCTEXT("LessSkillDescription", "Less description") : MoreLabel; });
			const auto Toggle=MakeNativeDesignAction(MoveTemp(A), SNew(STextBlock).Font(D.HelperFont).Text(Label));
			Toggle->SetToolTipText(Label);
#if WITH_ACCESSIBILITY
			Toggle->SetAccessibleBehavior(EAccessibleBehavior::Custom,Label);
#endif
			Body->AddSlot().AutoHeight().HAlign(HAlign_Left)[Toggle];
		}
		const FText Metadata = !Row->bConflict ? Row->Metadata : Row->Metadata.IsEmpty() ? LOCTEXT("SkillUpdateAvailable", "Update available") : FText::Format(LOCTEXT("SkillMetadataUpdate", "{Metadata} · Update available"), FFormatNamedArguments{{TEXT("Metadata"), Row->Metadata}});
		Body->AddSlot().AutoHeight().Padding(0,3,0,0)[SNew(STextBlock).Tag("NativeSettings.Skill.State").Text(Metadata)
			.Font(D.HelperFont).ColorAndOpacity(D.MutedText).AutoWrapText(true).Visibility(Metadata.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)];
		const auto PreviewHost=SNew(SBox).Tag("NativeSettings.Skill.PreviewHost");
		if (!Row->Path.IsEmpty())
		{
			auto Preview=MakeAction(LOCTEXT("PreviewSkill", "Preview"), "NativeSettings.Skill.Preview", [PreviewHost](SNativeMaintenanceSettings& Self, const TSharedPtr<FMaintenanceRow>& Current)
			{ Self.ToggleSkillPreview(Current,PreviewHost); },ENativeDesignEmphasis::Secondary);
			Preview.ToolTip=LOCTEXT("SkillPreviewHint", "Read the current local skill without editing or syncing it.");
			const auto Label=TAttribute<FText>::CreateLambda([Weak,WeakRow] { const auto Self=Weak.Pin(); const auto Current=WeakRow.Pin(); return !Self || !Current ? FText() : Self->PreviewRow.Pin()==Current ? LOCTEXT("HideSkillPreview", "Hide preview") : LOCTEXT("PreviewSkill", "Preview"); });
			const auto PreviewButton=MakeNativeDesignAction(MoveTemp(Preview),SNew(STextBlock).Font(D.LabelFont).Text(Label));
#if WITH_ACCESSIBILITY
			PreviewButton->SetAccessibleBehavior(EAccessibleBehavior::Custom,Label);
#endif
			auto Open=MakeAction(LOCTEXT("Open", "Open file"), "NativeSettings.Skill.Open", [](SNativeMaintenanceSettings&,const TSharedPtr<FMaintenanceRow>& Current)
			{ FPlatformProcess::LaunchFileInDefaultExternalApplication(*Current->Path); },ENativeDesignEmphasis::Quiet,ENativeDesignIcon::External);
			Body->AddSlot().AutoHeight().Padding(0,6,0,0)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[PreviewButton]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)[MakeNativeDesignAction(MoveTemp(Open))]];
			if (SkillPreview && PreviewRow.Pin()==Row) AttachSkillPreview(PreviewHost);
		}
		if (Row->bConflict)
		{
			auto Review=MakeAction(LOCTEXT("ReviewSkillUpdate", "Review update"), "NativeSettings.Skill.ReviewUpdate", [](SNativeMaintenanceSettings& Self,const TSharedPtr<FMaintenanceRow>& Current)
			{ Current->bUpdateExpanded=!Current->bUpdateExpanded; Self.List->RequestListRefresh(); Self.Wake.Request(); },ENativeDesignEmphasis::Quiet,ENativeDesignIcon::Warning);
			const auto ReviewLabel=TAttribute<FText>::CreateLambda([Weak,WeakRow] { const auto Self=Weak.Pin(); const auto Current=WeakRow.Pin(); return !Self || !Current ? FText() : Current->bUpdateExpanded ? LOCTEXT("HideSkillUpdate", "Hide update") : LOCTEXT("ReviewSkillUpdate", "Review update"); });
			const auto ReviewButton=MakeNativeDesignAction(MoveTemp(Review), SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(16).HeightOverride(16)[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Warning))]]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6,0)[SNew(STextBlock).Font(D.LabelFont).Text(ReviewLabel)]);
			ReviewButton->SetToolTipText(ReviewLabel);
#if WITH_ACCESSIBILITY
			ReviewButton->SetAccessibleBehavior(EAccessibleBehavior::Custom,ReviewLabel);
#endif
			Body->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,4,0,0)[ReviewButton];
			auto Decisions=SNew(SVerticalBox);
			Decisions->AddSlot().AutoHeight()[SNew(STextBlock).Tag("NativeSettings.Skill.UpdateExplanation").Font(D.BodyFont).AutoWrapText(true)
				.Text(LOCTEXT("SkillUpdateChoices", "Keep mine preserves your local edits. Replace with update replaces this skill's conflicting files with the available update."))];
			auto Open=MakeAction(LOCTEXT("Upstream", "Open update"),"NativeSettings.Skill.OpenUpdate",[](SNativeMaintenanceSettings&,const TSharedPtr<FMaintenanceRow>& Current)
			{ if(Current->bConflict && Current->bUpdateExpanded && !Current->Upstream.IsEmpty()) FPlatformProcess::LaunchFileInDefaultExternalApplication(*Current->Upstream); },ENativeDesignEmphasis::Quiet,ENativeDesignIcon::External);
			Decisions->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,6,0,0)[MakeNativeDesignAction(MoveTemp(Open))];
			auto Keep=MakeAction(LOCTEXT("Keep", "Keep mine"),"NativeSettings.Skill.Keep",[](SNativeMaintenanceSettings& Self,const TSharedPtr<FMaintenanceRow>& Current)
			{ if(Current->bConflict && Current->bUpdateExpanded) Self.LoadSkills(TEXT("keep-user"),Current->Id); },ENativeDesignEmphasis::Secondary);
			auto Take=MakeAction(LOCTEXT("Take", "Replace with update"),"NativeSettings.Skill.Replace",[](SNativeMaintenanceSettings& Self,const TSharedPtr<FMaintenanceRow>& Current)
			{ if(Current->bConflict && Current->bUpdateExpanded) Self.LoadSkills(TEXT("take-new"),Current->Id); },ENativeDesignEmphasis::Quiet);
			Decisions->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,4,0,0)[MakeNativeDesignAction(MoveTemp(Keep))];
			Decisions->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,4,0,0)[MakeNativeDesignAction(MoveTemp(Take))];
			Body->AddSlot().AutoHeight().Padding(0,6,0,0)[SNew(SBox).Tag("NativeSettings.Skill.UpdateDetails")
				.Visibility_Lambda([Weak,WeakRow] { const auto Self=Weak.Pin(); const auto Current=WeakRow.Pin(); return Self && Current && Current->bUpdateExpanded ? EVisibility::Visible : EVisibility::Collapsed; })
				[MakeNativeDesignCard(Decisions,FMargin(10))]];
		}
		Body->AddSlot().AutoHeight().Padding(0,4,0,0)[PreviewHost];
		return SNew(STableRow<TSharedPtr<FMaintenanceRow>>,Owner).Style(&FNativeChatStyle::Get().TranscriptRow).Padding(FMargin(2,6)).Tag("NativeSettings.Skill.Row")
			[MakeNativeDesignCard(Body,FMargin(14,12))];
	}
	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FMaintenanceRow> Row, const TSharedRef<STableViewBase>& Owner)
	{
		const auto& Style = FNativeChatStyle::Get();
		if (Kind == EMaintenanceKind::Skills) return GenerateSkillRow(Row, Owner);
		if (Kind == EMaintenanceKind::Crashes && Row->Crash)
		{
			const TWeakPtr<SNativeMaintenanceSettings> Weak = SharedThis(this);
			return SNew(STableRow<TSharedPtr<FMaintenanceRow>>, Owner).Style(&Style.TranscriptRow).Padding(FMargin(2,8))
				[BuildNativeCrashHistoryEntry(Row->Crash.ToSharedRef(), FSimpleDelegate::CreateLambda([Weak, WeakRow = TWeakPtr<FMaintenanceRow>(Row)] {
					if (auto Self = Weak.Pin()) Self->RequestCrash(WeakRow.Pin());
				}), TAttribute<bool>::CreateLambda([Weak] {
					// Constant-time presentation; exact row/visibility membership is
					// rechecked only when the explicit request callback executes.
					auto Self = Weak.Pin(); return Self && !Self->bBusy;
				}), FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) { Self->List->RequestListRefresh(); Self->Wake.Request(); } }))];
		}
		auto Actions = SNew(SVerticalBox);
		const auto PreviewHost = SNew(SBox).Tag("NativeSettings.Skill.PreviewHost");
		if (Kind == EMaintenanceKind::Integrations)
		{
			if (Row->IntegrationControls.bCanToggle)
				Actions->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,2)[Button(Row->IntegrationControls.bDisabledByUser ? LOCTEXT("UseAutomatically", "Use automatically") : LOCTEXT("DisableAutomatically", "Disable automatic use"),
					[this, Id = Row->Id, bDisable = !Row->IntegrationControls.bDisabledByUser] { ApplyIntegrationAction(Id, false, bDisable); }, TEXT("NativeSettings.Integration.Automatic"))];
			if (!Row->IntegrationControls.PluginsToEnable.IsEmpty())
				Actions->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0,2)[Button(LOCTEXT("Backing", "Enable required plugins"), [this, Id = Row->Id] { ApplyIntegrationAction(Id, true, false); }, TEXT("NativeSettings.Integration.EnablePlugins"), ENativeDesignEmphasis::Secondary)];
		}
		if (Row->Integration)
		{
			const TWeakPtr<SNativeMaintenanceSettings> Weak = SharedThis(this);
			const auto Notify = FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) { Self->List->RequestListRefresh(); Self->Wake.Request(); } });
			return SNew(STableRow<TSharedPtr<FMaintenanceRow>>, Owner).Style(&Style.TranscriptRow).Padding(FMargin(2,8)).Tag(FName(*(TEXT("NativeSettings.Integration.Row.") + Row->Id)))
				[MakeNativeDesignCard(BuildNativeIntegrationEntry(Row->Integration.ToSharedRef(), Row->Metadata, Actions,
					Notify, bNotifyIntegrationLayout ? Notify : FSimpleDelegate()))];
		}
		return SNew(STableRow<TSharedPtr<FMaintenanceRow>>, Owner).Style(&Style.TranscriptRow).Padding(FMargin(2,8))
		[MakeNativeDesignCard(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Row->Label)).Font(FNativeChatDesign::Get().SectionFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ToolTipText(FText::FromString(Row->Label))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)[SNew(STextBlock).Text(FText::FromString(Row->Detail.Left(1200))).AutoWrapText(true).Font(FNativeChatDesign::Get().BodyFont).ToolTipText(FText::FromString(Row->Detail))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)[SNew(STextBlock).Text(Row->Metadata).AutoWrapText(true).Font(FNativeChatDesign::Get().HelperFont)
			.ColorAndOpacity(FNativeChatDesign::Get().MutedText).Visibility(Row->Metadata.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,6,0,0)[Actions]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,4,0,0)[PreviewHost])];
	}
	void ShowUpdate()
	{
		const auto& Info = FNeoStackAIModule::GetUpdateInfo();
		const FText Installed = FText::Format(LOCTEXT("InstalledUpdateVersion", "Installed: {Version}"), FFormatNamedArguments{{TEXT("Version"), FText::FromString(FNeoStackAIModule::GetCurrentPluginVersion())}});
		FText Detail, Summary;
		switch (Info.State)
		{
		case EPluginUpdateState::Checking: Detail = LOCTEXT("CheckingUpdateDetails", "Checking for updates..."); break;
		case EPluginUpdateState::Failed: Detail = FText::FromString(Info.ErrorMessage); break;
		case EPluginUpdateState::UpdateAvailable:
			Detail = FText::Format(Info.bDownloadAvailable ? LOCTEXT("ReadyUpdateVersion", "Update available: {Version}. Ready to download.") : LOCTEXT("UnavailableUpdateVersion", "Update available: {Version}. A download is not available for this engine and platform yet."), FFormatNamedArguments{{TEXT("Version"), FText::FromString(Info.LatestVersion)}}); break;
		case EPluginUpdateState::Downloading:
			Detail = FText::Format(LOCTEXT("DownloadingUpdateDetails", "Downloading update: {Percent}%"), FFormatNamedArguments{{TEXT("Percent"), FMath::RoundToInt(FMath::Clamp(Info.DownloadProgress, 0.f, 1.f) * 100.f)}}); break;
		case EPluginUpdateState::Downloaded: Detail = Info.ErrorMessage.IsEmpty() ? LOCTEXT("DownloadedUpdateDetails", "Update downloaded and verified. Ready to install.") : FText::FromString(Info.ErrorMessage); break;
		case EPluginUpdateState::Installing: Detail = LOCTEXT("InstallingUpdateDetails", "Update installation is pending editor shutdown."); break;
		default: Detail = Info.bChecked ? LOCTEXT("NoNewUpdate", "No newer update reported.") : LOCTEXT("UpdatesNotChecked", "Updates have not been checked."); break;
		}
		const FText Text = FText::Format(LOCTEXT("FullUpdateDetails", "{Installed}\n{Detail}"), FFormatNamedArguments{{TEXT("Installed"), Installed}, {TEXT("Detail"), Detail}});
		// Preserve the previous action footprint during a recheck. Busy actions
		// remain disabled; removing them would move the other settings mid-click.
		if (Info.State != EPluginUpdateState::Checking)
		{
			if (DownloadButton) DownloadButton->SetVisibility((Info.State == EPluginUpdateState::UpdateAvailable && Info.bDownloadAvailable) || Info.State == EPluginUpdateState::Downloading ? EVisibility::Visible : EVisibility::Collapsed);
			if (InstallButton) InstallButton->SetVisibility(Info.State == EPluginUpdateState::Downloaded || Info.State == EPluginUpdateState::Installing ? EVisibility::Visible : EVisibility::Collapsed);
		}
		UpdateDetails = Text;
		switch (Info.State)
		{
		case EPluginUpdateState::Checking: Summary = LOCTEXT("Update97876b8380", "Checking"); break;
		case EPluginUpdateState::Failed: Summary = LOCTEXT("Update4de04cd91a", "Update failed"); break;
		case EPluginUpdateState::UpdateAvailable: Summary = Info.bDownloadAvailable ? LOCTEXT("Update21f1865b4f", "Update available") : LOCTEXT("Update65d05d1a8a", "Package unavailable"); break;
		case EPluginUpdateState::Downloading: Summary = FText::Format(LOCTEXT("DownloadingUpdateSummary", "Downloading {Percent}%"), FFormatNamedArguments{{TEXT("Percent"), FMath::RoundToInt(FMath::Clamp(Info.DownloadProgress, 0.f, 1.f) * 100.f)}}); break;
		case EPluginUpdateState::Downloaded: Summary = Info.ErrorMessage.IsEmpty() ? LOCTEXT("Update0bd33df8e5", "Ready to install") : LOCTEXT("Update646b9373f1", "Install postponed"); break;
		case EPluginUpdateState::Installing: Summary = LOCTEXT("Updatef767e7371e", "Closing editor"); break;
		default: Summary = Info.bChecked ? LOCTEXT("Update82fb1d5144", "Up to date") : LOCTEXT("Update22705e738a", "Not checked"); break;
		}
		SetStatus(Summary); Status->SetToolTipText(Text);
	}
	void ObserveUpdate()
	{
		bBusy = true; UpdateDeadline = FPlatformTime::Seconds() + (FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Downloading ? 1800 : 120);
		if (!UpdateTimer.IsValid()) UpdateTimer = RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeMaintenanceSettings::PollUpdate));
	}
	EActiveTimerReturnType PollUpdate(double, float)
	{
		ShowUpdate();
		if ((FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Checking || FNeoStackAIModule::GetUpdateInfo().State == EPluginUpdateState::Downloading) && FPlatformTime::Seconds() < UpdateDeadline) return EActiveTimerReturnType::Continue;
		bBusy = false; UpdateTimer.Reset(); return EActiveTimerReturnType::Stop;
	}
	TSharedPtr<SButton> DownloadButton, InstallButton;
	FText UpdateDetails;
	EMaintenanceKind Kind = EMaintenanceKind::Skills;
	TFunction<TArray<FNeoStackManagedExtension>()> IntegrationSource;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<TArray<FNativeSkillPreviewFixture>()> SkillSource;
	TFunction<void(const FString&, const FString&)> SkillAction;
	TOptional<FString> CrashHistoryPath;
	TFunction<bool(const FString&)> CrashRequest;
	TFunction<TSharedPtr<NeoStackCrashReports::FManualReportOperation>(const FString&, const FString&)> CrashPrepare;
	FNativeChatBackgroundJobs* CrashJobs = nullptr;
 TFunction<TSharedPtr<const NeoStackCrashReports::FManualReportReceipt>(const FString&, const FString&)> CrashReceiptLookup;
#endif
	TSharedPtr<NeoStackCrashReports::FManualReportOperation> CrashPreparation;
	TWeakPtr<FMaintenanceRow> CrashPreparationRow;
	TSharedPtr<SButton> CancelReportButton;
	TWeakPtr<FMaintenanceRow> PreviewRow;
	TWeakPtr<SBox> SkillPreviewHost;
	TSharedPtr<SWidget> SkillPreview;
	bool bNotifyIntegrationLayout = true;
	bool bBusy = false; double UpdateDeadline = 0;
	FString Search; FText LastAction; FNativeSettingsWake Wake{*this}; TWeakPtr<FActiveTimerHandle> UpdateTimer;
	FBackgroundJobScope Scope;
	TFuture<TOptional<FMaintenanceSnapshot>> Future;
	TWeakPtr<FActiveTimerHandle> WorkTimer;
	TOptional<FMaintenanceSnapshot> PendingSnapshot;
	int32 InstallIndex = 0;
	TArray<TSharedPtr<FMaintenanceRow>> InstalledRows, RetiredRows;
	TArray<TSharedPtr<FMaintenanceRow>> Rows, Visible;
	TSharedPtr<SListView<TSharedPtr<FMaintenanceRow>>> List;
	TSharedPtr<STextBlock> Status;
};
TSharedRef<SWidget> BuildNativeSkillsSettings() { return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Skills).Tag("NativeSettings.Content.Skills"); }
TSharedRef<SWidget> BuildNativeIntegrationsSettings() { return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Integrations).Tag("NativeSettings.Content.Integrations"); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeCrashesSettingsForTest(const FString& HistoryPath,
	TFunction<bool(const FString&)> Request, FNativeChatBackgroundJobs& Jobs)
{
	return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Crashes)
		.CrashHistoryPath(TOptional<FString>(HistoryPath)).CrashRequest(MoveTemp(Request)).CrashJobs(&Jobs);
}
TSharedRef<SWidget> BuildNativeCrashesPreparationForTest(const FString& HistoryPath,
	TFunction<TSharedPtr<NeoStackCrashReports::FManualReportOperation>(const FString&, const FString&)> Prepare,
	FNativeChatBackgroundJobs& HistoryJobs,
 TFunction<TSharedPtr<const NeoStackCrashReports::FManualReportReceipt>(const FString&, const FString&)> ReceiptLookup)
{
	return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Crashes)
		.CrashHistoryPath(TOptional<FString>(HistoryPath)).CrashPrepare(MoveTemp(Prepare)).CrashJobs(&HistoryJobs).CrashReceiptLookup(MoveTemp(ReceiptLookup));
}
TSharedRef<SWidget> BuildNativeSkillsSettingsForTest(TFunction<TArray<FNativeSkillPreviewFixture>()> Source,
	TFunction<void(const FString&, const FString&)> Action)
{
	return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Skills).SkillSource(MoveTemp(Source)).SkillAction(MoveTemp(Action));
}
TSharedPtr<SWidget> GetNativeSkillPreviewForTest(const TSharedRef<SWidget>& Settings)
{
	return StaticCastSharedRef<SNativeMaintenanceSettings>(Settings)->GetSkillPreviewForTest();
}
TSharedRef<SWidget> BuildNativeIntegrationsSettingsForTest(TFunction<TArray<FNeoStackManagedExtension>()> Source, bool bNotifyLayoutChanges)
{
	return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Integrations).IntegrationSource(MoveTemp(Source)).NotifyIntegrationLayout(bNotifyLayoutChanges);
}
#endif
TSharedRef<SWidget> BuildNativeCrashesSettings() { return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::Crashes).Tag("NativeSettings.Content.Crashes"); }
TSharedRef<SWidget> BuildNativeAboutSettings() { return SNew(SNativeMaintenanceSettings).Kind(EMaintenanceKind::About).Tag("NativeSettings.Content.About"); }
}
#undef LOCTEXT_NAMESPACE
