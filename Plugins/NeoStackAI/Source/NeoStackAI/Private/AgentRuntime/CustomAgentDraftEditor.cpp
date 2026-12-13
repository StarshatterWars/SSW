// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/CustomAgentDraftEditor.h"

#include "ACPSettings.h"
#include "NativeChat/NativeChatDesign.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "DetailsViewArgs.h"
#include "IStructureDetailsView.h"
#include "IDetailsView.h"
#include "IDetailCustomization.h"
#include "DetailLayoutBuilder.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.CustomAgentDraftEditor"

namespace NeoStackCustomAgents
{
namespace
{
class FNativeDraftDetails final : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Builder) override
    {
        Builder.EditCategory(TEXT("Custom adapters"), LOCTEXT("CustomAdaptersCategory", "Custom adapters"));
        Builder.EditCategory(TEXT("Executable overrides"), LOCTEXT("ExecutableOverridesCategory", "Executable overrides"));
    }
};
FACPCustomAgentDraft Snapshot(const UACPSettings& Settings)
{
	FACPCustomAgentDraft Result;
	Result.CustomAgents = Settings.CustomAgents;
	Result.AgentPathOverrides = Settings.AgentPathOverrides;
	return Result;
}

bool OwnsLaunchFields(const FConfigCommandStream& Stream)
{
	const auto* Section = Stream.Find(TEXT("/Script/NeoStackAI.ACPSettings"));
	return Section && (Section->Contains(FName(TEXT("CustomAgents"))) || Section->Contains(FName(TEXT("AgentPathOverrides"))));
}

bool CollectConfigSources(const FString& Defaults, const FString& Generated, TArray<FString>& Paths, FString& Error)
{
	check(IsInGameThread());
	const FConfigBranch* Branch = GConfig ? GConfig->FindBranchWithNoReload(FName(TEXT("NeoStackAI")), Generated) : nullptr;
	if (!Branch || Branch->bIsSafeUnloaded || !Branch->bIsHierarchical)
	{ Error = TEXT("The active custom-agent config hierarchy is unavailable. Reopen NeoStack settings → Advanced before saving."); return false; }
	if (Branch->Hierarchy.Num() > 64 || Branch->StaticLayers.Num() > 64)
	{ Error = TEXT("The active custom-agent config hierarchy is too large for this checked editor."); return false; }
	if (OwnsLaunchFields(Branch->CommandLineOverrides))
	{ Error = TEXT("Command-line overrides supply custom-agent fields. Remove those overrides before using this checked editor."); return false; }
	for (const auto& Pair : Branch->Hierarchy)
	{
		const FString Path(Pair.Value);
		if (!FPaths::IsSamePath(Path, Defaults) && !FPaths::IsSamePath(Path, Generated)) Paths.AddUnique(Path);
	}
	for (const auto& Pair : Branch->StaticLayers)
	{
		if (!FPaths::IsSamePath(Pair.Key, Defaults) && !FPaths::IsSamePath(Pair.Key, Generated) && OwnsLaunchFields(Pair.Value))
		{ Error = TEXT("An additional loaded config layer supplies custom-agent fields: ") + Pair.Key + TEXT(". Resolve that source before saving."); return false; }
	}
	int32 Count = 0;
	for (FConfigBranch::DynamicLayerList::TIterator Node(Branch->DynamicLayers.GetHead()); Node; ++Node)
	{
		if (++Count > 64) { Error = TEXT("Too many dynamic config layers are active for this checked editor."); return false; }
		const FConfigCommandStream* Stream = Node.GetNode()->GetValue();
		if (!Stream) continue;
		if (OwnsLaunchFields(*Stream))
		{ Error = TEXT("A dynamic plugin or hotfix config layer supplies custom-agent fields. Resolve that source before saving."); return false; }
		if (!Stream->Filename.IsEmpty()) Paths.AddUnique(Stream->Filename);
	}
	return true;
}
}

class SCustomAgentDraftEditor final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCustomAgentDraftEditor) : _Runtime(nullptr) {}
		SLATE_ARGUMENT(FDraftFiles, Files)
		SLATE_ARGUMENT(TFunction<bool(FACPCustomAgentDraft&)>, ReadLive)
		SLATE_ARGUMENT(TFunction<bool(const FACPCustomAgentDraft&, FString&)>, CommitLive)
		SLATE_ARGUMENT(FRuntimeHostSessionBridge*, Runtime)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Files = Args._Files; ReadLive = Args._ReadLive; CommitLive = Args._CommitLive;
		Runtime = Args._Runtime;
		const auto& Design = NeoStackNativeChat::FNativeChatDesign::Get();
		Data = MakeShared<FStructOnScope>(FACPCustomAgentDraft::StaticStruct());
		if (ReadLive && ReadLive(LiveAtOpen)) Draft() = LiveAtOpen;
		else Status = LOCTEXT("Draftc77ab19cc2", "Plugin settings are unavailable. Reopen NeoStack settings → Advanced.");
		FACPCustomAgentDraft Loaded;
		FString Error;
		if (ReadDraftFiles(Files, Loaded, Baseline, Error)) { Draft() = MoveTemp(Loaded); CaptureSaved(); }
		else Status = FText::FromString(Error);
		if (Status.IsEmpty()) Status = LOCTEXT("Draft878883b258", "Save changes before applying them to new chats, or restart the editor after saving.");
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SExpandableArea)
				.InitiallyCollapsed(true)
				.OnAreaExpansionChanged_Lambda([this](bool bExpanded) { if (bExpanded) EnsureDetails(); })
				.HeaderContent()[SNew(STextBlock).Font(Design.LabelFont).Text(LOCTEXT("EditCustomAdaptersAndExecutableOverridesfde0d2", "Edit custom adapters and executable overrides"))]
				.BodyContent()
				[
					SAssignNew(DetailsHost, SBox).MaxDesiredHeight(420)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 4))
				+ SWrapBox::Slot()
				[SNew(SButton).ButtonStyle(&Design.PrimaryButton).ContentPadding(FMargin(12,8)).Text(LOCTEXT("SaveForNextStart643186", "Save for next start")).IsEnabled_Lambda([this] { return Baseline.bValid; })
					.OnClicked_Lambda([this] { Save(); return FReply::Handled(); })]
				+ SWrapBox::Slot()
				[SNew(SButton).ButtonStyle(&Design.SecondaryButton).ContentPadding(FMargin(12,8)).Text(LOCTEXT("ApplyToNewChats10ab1f", "Apply to new chats"))
					.IsEnabled_Lambda([this] { return CanApply(); }).OnClicked_Lambda([this] { Apply(); return FReply::Handled(); })]
				+ SWrapBox::Slot()
				[SNew(SButton).ButtonStyle(&Design.QuietButton).ContentPadding(FMargin(12,8)).Text(LOCTEXT("DiscardDraftAndReload65b601", "Discard draft and reload"))
					.OnClicked_Lambda([this] { Reload(); return FReply::Handled(); })]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[SAssignNew(StatusText, STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(true).Text(Status)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[SAssignNew(ApplyStatusText, STextBlock).Font(Design.HelperFont).ColorAndOpacity(Design.MutedText).AutoWrapText(true)]
		];
		if (Runtime) Runtime->OnAgentConfigurationApplyChanged().AddSP(this, &SCustomAgentDraftEditor::RefreshApplyStatus);
		RefreshApplyStatus();
	}

	~SCustomAgentDraftEditor()
	{
		if (Runtime) Runtime->OnAgentConfigurationApplyChanged().RemoveAll(this);
		if (Details) Details->GetOnFinishedChangingPropertiesDelegate().RemoveAll(this);
		if (Details) Details->SetStructureData(nullptr);
		Details.Reset();
		Data.Reset();
	}

	FACPCustomAgentDraft& Draft() const { return *reinterpret_cast<FACPCustomAgentDraft*>(Data->GetStructMemory()); }
	void SetDraft(const FACPCustomAgentDraft& Value)
	{
		Draft() = Value;
		bDraftDirty = true;
		if (Details) Details->SetStructureData(Data);
		SetStatus(LOCTEXT("Draftae0d0dcc18", "Unsaved custom-agent draft. Save for next editor start."));
	}
	bool Save()
	{
		FACPCustomAgentDraft Current;
		if (!ReadLive || !ReadLive(Current)) { SetStatus(LOCTEXT("Draftb289d51a3d", "Plugin settings are unavailable. Your draft has not been saved.")); return false; }
		if (!DraftsEqual(Current, LiveAtOpen))
		{ SetStatus(LOCTEXT("Draftf2b4c6e262", "Custom settings changed in another editor. Your draft is retained; discard and reload before saving.")); return false; }
		const FDraftSaveResult Result = SaveDraftChecked(Files, Baseline, Draft());
		if (!Result.bSucceeded) { SetStatus(Result.Error); return false; }
		// This synchronous commit follows the checked file replacement. Do not
		// invoke PostEditChangeProperty/SaveConfig or refresh active runtimes.
		Baseline = Result.Baseline;
		FString CommitError;
		if (!CommitLive || !CommitLive(Draft(), CommitError))
		{
			SetStatus(FText::Format(LOCTEXT("SavedCacheRefreshFailed", "Default settings were saved, but the editor cache could not be refreshed. {Error} Restart and recheck the custom settings before using them."), FFormatNamedArguments{{TEXT("Error"), FText::FromString(CommitError)}}));
			return false;
		}
		LiveAtOpen = Draft();
		CaptureSaved();
		SetStatus(Result.bChanged ? LOCTEXT("Draftf36c1c7c0b", "Custom configuration saved for the next editor start. Apply it to new chats now, or restart the editor.")
			: LOCTEXT("Draft5f4ba89a2b", "Custom configuration is already saved for the next editor start. The running runtime has not been refreshed."));
		return true;
	}
	FString GetStatus() const { return Status.ToString(); }
	bool HasTimer() const { return HasActiveTimers(); }
#if WITH_DEV_AUTOMATION_TESTS
	bool CanApplyForTest() const { return CanApply(); }
	void ReloadForTest() { Reload(); }
	bool DetailsAreDetachedForTest()
	{
		EnsureDetails();
		return Details && Details->GetDetailsView() && Details->GetDetailsView()->GetSelectedObjects().IsEmpty();
	}
#endif

private:
	static FString RevisionOf(const FDraftBaseline& Value)
	{ return Value.DefaultsRevision + TEXT("-") + Value.GeneratedRevision + TEXT("-") + Value.AdditionalRevision; }
	void CaptureSaved()
	{
		SavedDraft = Draft(); SavedRevision = RevisionOf(Baseline); bHasSavedDraft = Baseline.bValid; bDraftDirty = false;
		if (Runtime) Runtime->NoteSavedAgentConfiguration(SavedRevision);
		RefreshApplyStatus();
	}
	bool CanApply() const
	{
		if (!Runtime || !bHasSavedDraft || bDraftDirty || !Runtime->CanApplyAgentConfiguration()) return false;
		const auto& Value = Runtime->GetAgentConfigurationApplyState();
		return Value.State != FRuntimeHostSessionBridge::EAgentConfigurationApplyState::Applied || Value.AppliedRevision != SavedRevision;
	}
	bool Apply()
	{
		if (!CanApply()) { SetStatus(LOCTEXT("Draft99d6efd018", "Save the draft first. Live apply requires a connected runtime that supports verified configuration receipts.")); return false; }
		FACPCustomAgentDraft Current, CurrentLive;
		FDraftBaseline CurrentBaseline;
		FString Error;
		if (!ReadDraftFiles(Files, Current, CurrentBaseline, Error) || RevisionOf(CurrentBaseline) != SavedRevision
			|| !DraftsEqual(Current, SavedDraft) || !ReadLive || !ReadLive(CurrentLive) || !DraftsEqual(CurrentLive, LiveAtOpen))
		{
			SetStatus(FText::Format(LOCTEXT("SavedDraftChanged", "Saved settings changed since this draft was loaded. Discard and reload before applying. {Error}"), FFormatNamedArguments{{TEXT("Error"), FText::FromString(Error)}})); return false;
		}
		const bool bAccepted = Runtime->ApplySavedAgentConfiguration(SavedDraft, SavedRevision, Error);
		if (!bAccepted) SetStatus(Error);
		RefreshApplyStatus(); return bAccepted;
	}
	void RefreshApplyStatus()
	{
		if (!ApplyStatusText) return;
		FText Message;
		if (Runtime && bHasSavedDraft)
		{
			const auto& Value = Runtime->GetAgentConfigurationApplyState();
			Message = Value.SavedRevision == SavedRevision || Value.SubmittedRevision == SavedRevision || Value.AppliedRevision == SavedRevision
				? FText::FromString(Value.Message) : LOCTEXT("Draftf258ea09c0", "Saved configuration has not been applied to this runtime.");
			if (!Runtime->CanApplyAgentConfiguration() && !Value.IsPending() && Value.State != FRuntimeHostSessionBridge::EAgentConfigurationApplyState::Applied)
				Message = LOCTEXT("Draftd662621727", "Live apply requires a connected runtime with configuration receipts. Saved changes remain available after an editor restart.");
		}
		ApplyStatusText->SetText(Message);
	}
	void SetStatus(const FString& Value) { SetStatus(FText::FromString(Value)); }
	void SetStatus(const FText& Value)
	{
		Status = Value;
		if (StatusText) StatusText->SetText(Status);
	}
	void EnsureDetails()
	{
		if (Details) return;
		FPropertyEditorModule* Module = FModuleManager::LoadModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor"));
		if (!Module) { SetStatus(LOCTEXT("Draft4771238705", "The property editor is unavailable. Reopen NeoStack settings → Advanced.")); return; }
		FDetailsViewArgs Args;
		Args.bAllowSearch = false; Args.bShowOptions = false; Args.bShowScrollBar = true;
		Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		// No notify hook and no UObject: the outer settings editor cannot
		// auto-save partial edits through its normal CDO property pipeline.
		Details = Module->CreateStructureDetailView(Args, FStructureDetailsViewArgs(), Data);
        Details->GetDetailsView()->SetGenericLayoutDetailsDelegate(FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FNativeDraftDetails>(); }));
        Details->GetDetailsView()->ForceRefresh();
		Details->GetOnFinishedChangingPropertiesDelegate().AddSP(this, &SCustomAgentDraftEditor::OnDraftChanged);
		DetailsHost->SetContent(Details->GetWidget().ToSharedRef());
	}
	void OnDraftChanged(const FPropertyChangedEvent&)
	{
		bDraftDirty = true;
		SetStatus(LOCTEXT("Draftae0d0dcc18", "Unsaved custom-agent draft. Save for next editor start."));
	}
	void Reload()
	{
		FACPCustomAgentDraft Loaded, Current;
		FDraftBaseline Next;
		FString Error;
		if (!ReadLive || !ReadLive(Current) || !ReadDraftFiles(Files, Loaded, Next, Error))
		{ SetStatus(Error.IsEmpty() ? LOCTEXT("Draftee9d3997ef", "Plugin settings are unavailable. Your draft is retained.") : FText::Format(LOCTEXT("DraftRetained", "{Error} Your draft is retained."), FFormatNamedArguments{{TEXT("Error"), FText::FromString(Error)}})); return; }
		Draft() = MoveTemp(Loaded); LiveAtOpen = MoveTemp(Current); Baseline = MoveTemp(Next);
		CaptureSaved();
		if (Details) Details->SetStructureData(Data);
		SetStatus(LOCTEXT("Draft17979335a4", "Reloaded saved custom settings. Apply them to new chats, or restart the editor."));
	}
	FDraftFiles Files;
	FDraftBaseline Baseline;
	FACPCustomAgentDraft LiveAtOpen;
	TSharedPtr<FStructOnScope> Data;
	TSharedPtr<IStructureDetailsView> Details;
	TSharedPtr<SBox> DetailsHost;
	TSharedPtr<STextBlock> StatusText;
	TSharedPtr<STextBlock> ApplyStatusText;
	FRuntimeHostSessionBridge* Runtime = nullptr;
	FACPCustomAgentDraft SavedDraft;
	FString SavedRevision;
	bool bHasSavedDraft = false;
	bool bDraftDirty = false;
	TFunction<bool(FACPCustomAgentDraft&)> ReadLive;
	TFunction<bool(const FACPCustomAgentDraft&, FString&)> CommitLive;
	FText Status;
};

TSharedRef<SWidget> BuildCustomAgentDraftEditor(TWeakObjectPtr<UACPSettings> Settings)
{
	FDraftFiles Files;
	if (const UACPSettings* Object = Settings.Get())
	{
		Files.DefaultsPath = FPaths::ConvertRelativePathToFull(Object->GetDefaultConfigFilename());
		if (GConfig) Files.GeneratedPath = FPaths::ConvertRelativePathToFull(GConfig->GetConfigFilename(TEXT("NeoStackAI")));
	}
	Files.CollectAdditionalPaths = [Defaults = Files.DefaultsPath, Generated = Files.GeneratedPath](TArray<FString>& Paths, FString& Error)
	{ return CollectConfigSources(Defaults, Generated, Paths, Error); };
	return SNew(SCustomAgentDraftEditor).Files(Files).Runtime(&FRuntimeHostSessionBridge::Get())
		.ReadLive([Settings](FACPCustomAgentDraft& Out)
		{
			const UACPSettings* Object = Settings.Get();
			if (!Object || IsEngineExitRequested()) return false;
			Out = Snapshot(*Object); return true;
		})
		.CommitLive([Settings, Files](const FACPCustomAgentDraft& Draft, FString& Error)
		{
			if (UACPSettings* Object = Settings.Get())
			{
				FConfigFile* Cache = GConfig && !IsEngineExitRequested() ? GConfig->Find(Files.GeneratedPath) : nullptr;
				if (!Cache) { Error = LOCTEXT("Draftc963fd9210", "The active config cache is unavailable.").ToString(); return false; }
				if (!RefreshDraftCache(*Cache, Draft, Error)) return false;
				Object->CustomAgents = Draft.CustomAgents;
				Object->AgentPathOverrides = Draft.AgentPathOverrides;
				return true;
			}
			Error = LOCTEXT("Draftd10f10eb02", "Plugin settings are unavailable.").ToString();
			return false;
		});
}

#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildCustomAgentDraftEditorForTest(const FDraftFiles& Files, FACPCustomAgentDraft& Live, FRuntimeHostSessionBridge* Runtime)
{
	return SNew(SCustomAgentDraftEditor).Files(Files).Runtime(Runtime)
		.ReadLive([&Live](FACPCustomAgentDraft& Out) { Out = Live; return true; })
		.CommitLive([&Live](const FACPCustomAgentDraft& Draft, FString&) { Live = Draft; return true; });
}
bool CanApplyCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->CanApplyForTest(); }
void ReloadCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->ReloadForTest(); }
void SetCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget, const FACPCustomAgentDraft& Draft)
{ StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->SetDraft(Draft); }
FACPCustomAgentDraft GetCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->Draft(); }
bool SaveCustomAgentDraftForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->Save(); }
FString GetCustomAgentDraftStatusForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->GetStatus(); }
bool CustomAgentDraftHasTimerForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->HasTimer(); }
bool CustomAgentDraftDetailsAreDetachedForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SCustomAgentDraftEditor>(Widget)->DetailsAreDetachedForTest(); }
#endif
}

#undef LOCTEXT_NAMESPACE
