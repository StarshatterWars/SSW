// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatIndexingSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "Widgets/Input/SComboButton.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ProjectIndexManager.h"
#include "String/LexFromString.h"
#include "Styling/AppStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatIndexingSettings"

namespace NeoStackNativeChat
{
namespace ProjectIndex = NeoStackProjectIndex;
class SNativeIndexingSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeIndexingSettings) : _Manager(nullptr) {}
		SLATE_ARGUMENT(UProjectIndexManager*, Manager)
		SLATE_ARGUMENT(TSharedPtr<FNativeIndexingDraft>, Draft)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Manager = Args._Manager; Draft = Args._Draft ? Args._Draft : MakeShared<FNativeIndexingDraft>();
		const auto& Design = FNativeChatDesign::Get();
		TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		ChildSlot[SNew(SScrollBox).Tag("NativeSettings.Indexing.Scroll").ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot()[Body]];
		Body->AddSlot().AutoHeight()[MakeNativeDesignHeading(LOCTEXT("ProjectIndexing565690", "Project indexing"))];
		Body->AddSlot().AutoHeight().Padding(0,6,0,0)[FullWidthLabel(LOCTEXT("Indexing54b13f8650", "Agent retrieval is not connected yet."), "NativeSettings.Indexing.Intro")];
		const auto Section = [&Body, &Design](FText Title, TArray<TSharedRef<SWidget>> Rows)
		{
			Body->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,10)
			[SNew(STextBlock).Text(Title).Font(Design.SectionFont).ColorAndOpacity(Design.Text)];
			Body->AddSlot().AutoHeight()[MakeNativeDesignGroup(MoveTemp(Rows))];
		};
		StatusText = FullWidthLabel(FText(), "NativeSettings.Indexing.Status");
		ErrorText = FullWidthLabel(FText(), "NativeSettings.Indexing.Error");
		KeyStatus = FullWidthLabel(FText(), "NativeSettings.Indexing.KeyStatus");
		Section(LOCTEXT("Embedding65e872", "Embedding"), {
			Row(LOCTEXT("Provider7ceee3", "Provider"), LOCTEXT("ChooseTheEmbeddingServiceb8cec5", "Choose the embedding service."), SNew(SComboButton).Tag("NativeSettings.Indexing.Provider")
				.IsEnabled_Lambda([this] { return CanEdit(); })
				.ButtonContent()[SNew(STextBlock).Font(Design.BodyFont).Text_Lambda([this] { return (Draft->Values.Provider == TEXT("custom") ? LOCTEXT("Custom081ae3", "Custom") : LOCTEXT("Openrouter12ecf7", "OpenRouter")); })]
				.OnGetMenuContent_Lambda([this]
				{
					const auto Options = SNew(SVerticalBox);
					for (const FString Provider : {FString(TEXT("openrouter")), FString(TEXT("custom"))})
					{
						const bool Custom = Provider == TEXT("custom");
						FNativeDesignAction Choice; Choice.Label = (Custom ? LOCTEXT("Custom081ae3", "Custom") : LOCTEXT("Openrouter12ecf7", "OpenRouter"));
						Choice.OnClicked = FOnClicked::CreateSPLambda(this, [this, Provider] { Draft->Values.Provider = Provider; Dirty(); FSlateApplication::Get().DismissAllMenus(); return FReply::Handled(); });
						const FText ChoiceLabel = Choice.Label;
						Options->AddSlot().AutoHeight()[MakeNativeDesignCardAction(MakeNativeDesignOptionCopy(ChoiceLabel,
							(Custom ? LOCTEXT("UseYourOwnEndpoint9c6791", "Use your own endpoint.") : LOCTEXT("UseYourOpenrouterAccount5dfe1a", "Use your OpenRouter account.")), NativeDesignIconBrush(Custom ? ENativeDesignIcon::Settings : ENativeDesignIcon::Globe)), MoveTemp(Choice))];
					}
					return Options;
				})),
			TextField(LOCTEXT("Endpoint92ec63", "Endpoint"), LOCTEXT("CustomProviderUrl2ac7e5", "Custom provider URL."), "NativeSettings.Indexing.Endpoint", Endpoint, [this](const FString& V) { Draft->Values.EndpointUrl = V; }),
			TextField(LOCTEXT("Model68c2cc", "Model"), LOCTEXT("EmbeddingModelIdentifier76c543", "Embedding model identifier."), "NativeSettings.Indexing.Model", Model, [this](const FString& V) { Draft->Values.Model = V; }),
			TextField(LOCTEXT("Dimensions9f4ca9", "Dimensions"), LOCTEXT("WholeNumberFrom1To16384a569da", "Whole number from 1 to 16384."), "NativeSettings.Indexing.Dimensions", Dimensions, [this](const FString& V) { Draft->Dimensions = V; }),
			Row(LOCTEXT("ApiKeycf678c", "API key"), LOCTEXT("LeaveBlankToKeepTheSavedKeyd12cc7", "Leave blank to keep the saved key."), SAssignNew(Key, SEditableTextBox).Tag("NativeSettings.Indexing.Key").IsPassword(true)
				.Font(Design.BodyFont).HintText(LOCTEXT("NewKey264458", "New key")).IsEnabled_Lambda([this] { return CanEdit(); })
				.OnTextChanged_Lambda([this](const FText&) { if (!bUpdating) { bSecretDirty = true; bClearKey = false; RefreshState(); } })),
			Toggle(LOCTEXT("RemoveKey582d9a", "Remove key"), LOCTEXT("RemoveTheSavedIndexingKeyOnApplycaed56", "Remove the saved indexing key on apply."), "NativeSettings.Indexing.RemoveKey",
				[this] { return bClearKey; }, [this](bool Value) { bClearKey = Value; bSecretDirty = true; RefreshState(); })
		});
		Section(LOCTEXT("Content4f9be0", "Content"), {
			Scope(LOCTEXT("Blueprintsf169a8", "Blueprints"), LOCTEXT("NamesAndTypesaa01cc", "Names and types."), &ProjectIndex::FScope::bBlueprints),
			Scope(LOCTEXT("Cfc2b42", "C++"), LOCTEXT("SourceFilesAndHeaders3e5e63", "Source files and headers."), &ProjectIndex::FScope::bCppFiles),
			Scope(LOCTEXT("Assets20e338", "Assets"), LOCTEXT("OtherAssetNamesAndTypes5447e0", "Other asset names and types."), &ProjectIndex::FScope::bAssets),
			Scope(LOCTEXT("Levelsed47f0", "Levels"), LOCTEXT("LevelNamesAndTypesb03b33", "Level names and types."), &ProjectIndex::FScope::bLevels),
			Scope(LOCTEXT("Configuration754164", "Configuration"), LOCTEXT("ProjectConfigurationFiles3c27f7", "Project configuration files."), &ProjectIndex::FScope::bConfig),
			Scope(LOCTEXT("Documents687c82", "Documents"), LOCTEXT("TextDocumentsa008f1", "Text documents."), &ProjectIndex::FScope::bDocuments),
			Toggle(LOCTEXT("AutoRebuild7b8b14", "Auto rebuild"), LOCTEXT("RebuildChangedContentAfterTheFirstBuilda71a70", "Rebuild changed content after the first build."), "NativeSettings.Indexing.AutoIndexLabel",
				[this] { return Draft->Values.bAutoIndex; }, [this](bool Value) { Draft->Values.bAutoIndex = Value; Dirty(); })
		});
		Section(LOCTEXT("Indexc2df9b", "Index"), {
			Row(LOCTEXT("SaveChanges179359", "Save changes"), LOCTEXT("ApplyTheCurrentDraft22ed31", "Apply the current draft."), Action(LOCTEXT("Applycfea41", "Apply"), "NativeSettings.Indexing.Apply",
				[this] { return CanApply() && (Draft->bDirty || bSecretDirty); }, [this] { return Apply(); }, ENativeDesignEmphasis::Primary)),
			Row(LOCTEXT("ReloadSettings035e37", "Reload settings"), LOCTEXT("DiscardUnsavedChanges712c80", "Discard unsaved changes."), Action(LOCTEXT("Reloadcce715", "Reload"), "NativeSettings.Indexing.Reload",
				[this] { auto M = Manager.Get(); return M && !M->GetStatus().bBusy; }, [this] { return Reload(); })),
			Row(LOCTEXT("BuildIndex453271", "Build index"), LOCTEXT("SendSelectedTextToTheEmbeddingService80a4e4", "Send selected text to the embedding service."), Action(LOCTEXT("Buildbbd80c", "Build"), "NativeSettings.Indexing.Build",
				[this] { return CanApply() && !Draft->bDirty && !bSecretDirty; }, [this] { FString Error; if (auto M = Manager.Get()) if (!M->RequestBuild(Error)) SetError(Error); return FReply::Handled(); })),
			Row(LOCTEXT("CancelBuild8d2b0f", "Cancel build"), LOCTEXT("StopAnActiveCancellableOperation05fbfe", "Stop an active cancellable operation."), Action(LOCTEXT("Cancel77dfd2", "Cancel"), "NativeSettings.Indexing.Cancel",
				[this] { auto M = Manager.Get(); return M && M->GetStatus().bBusy && M->GetStatus().bCanCancel; }, [this] { FString Error; if (auto M = Manager.Get()) if (!M->RequestCancel(Error)) SetError(Error); return FReply::Handled(); })),
			Row(LOCTEXT("StoredIndexa4e029", "Stored index"), LOCTEXT("ClearRequiresASecondClicka5375c", "Clear requires a second click."), Action(LOCTEXT("Clear719ea3", "Clear"), "NativeSettings.Indexing.Clear",
				[this] { auto M = Manager.Get(); return M && !M->GetStatus().bBusy; }, [this] { if (!bConfirmClear) { bConfirmClear = true; Wake.Request(); } else { bConfirmClear = false; FString Error; if (auto M = Manager.Get()) if (!M->RequestClear(Error)) SetError(Error); } return FReply::Handled(); }, ENativeDesignEmphasis::Secondary, true))
		});
		Body->AddSlot().AutoHeight().Padding(0,12)[StatusText.ToSharedRef()];
		Body->AddSlot().AutoHeight()[ErrorText.ToSharedRef()];
		const auto Details = SNew(SVerticalBox);
		Details->AddSlot().AutoHeight()[FullWidthLabel(LOCTEXT("Indexinge90c3a813b", "Build sends selected text to the configured embedding endpoint; automatic rebuilds can make additional requests."), "NativeSettings.Indexing.EmbeddingNotice")];
		Details->AddSlot().AutoHeight().Padding(0,8)[FullWidthLabel(LOCTEXT("Indexing4ba59319b1", "Unreal assets include names and types; PDF extraction and agent retrieval are not connected."), "NativeSettings.Indexing.Limits")];
		Details->AddSlot().AutoHeight()[KeyStatus.ToSharedRef()];
		Body->AddSlot().AutoHeight().Padding(0,12)[MakeNativeDesignDetails(Details, "NativeSettings.Indexing.Details")];
		if (auto M = Manager.Get()) Handle = M->OnChanged.AddSP(this, &SNativeIndexingSettings::RefreshState);
		RefreshState();
	}
	~SNativeIndexingSettings() { Wake.Stop(); if (auto M = Manager.Get()) M->OnChanged.Remove(Handle); }
private:
	TWeakObjectPtr<UProjectIndexManager> Manager;
	TSharedPtr<FNativeIndexingDraft> Draft;
	FDelegateHandle Handle;
	TSharedPtr<SEditableTextBox> Endpoint, Model, Dimensions, Key;
	TSharedPtr<STextBlock> StatusText, ErrorText, KeyStatus;
	FNativeSettingsWake Wake{*this};
	bool bUpdating = false, bSecretDirty = false, bClearKey = false, bApplyPending = false, bReloadPending = false, bConfirmClear = false;
	uint64 SubmittedSaveSerial = 0;
	FString LastSeenIndexTime;
	bool bLastSeenHasIndex = false;
	TSharedRef<STextBlock> FullWidthLabel(const FText& Text, FName LabelTag)
	{
		const auto Result = SNew(STextBlock).Tag(LabelTag).Text(Text).Font(FNativeChatDesign::Get().HelperFont)
			.ColorAndOpacity(FNativeChatDesign::Get().MutedText).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
		Result->SetToolTipText(TAttribute<FText>::CreateLambda([Weak = TWeakPtr<STextBlock>(Result)] { const auto Label = Weak.Pin(); return Label ? Label->GetText() : FText::GetEmpty(); }));
		return Result;
	}
	TSharedRef<SWidget> Row(FText Title, FText Description, TSharedRef<SWidget> Control)
	{
		return MakeNativeDesignSettingRow(Title, Description, Control,
			ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal);
	}
	TSharedRef<SWidget> Toggle(FText Title, FText Description, FName ControlTag, TFunction<bool()> Get, TFunction<void(bool)> Set)
	{
		FNativeDesignSwitch Switch; Switch.Label = Title; Switch.Tag = ControlTag;
		Switch.IsEnabled = TAttribute<bool>::CreateLambda([this] { return CanEdit(); });
		Switch.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([Get] { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
		Switch.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [Set](ECheckBoxState State) { Set(State == ECheckBoxState::Checked); });
		return Row(Title, Description, MakeNativeDesignSwitch(MoveTemp(Switch)));
	}
	TSharedRef<SWidget> Action(FText Title, FName ActionTag, TFunction<bool()> Enabled, TFunction<FReply()> Click,
		ENativeDesignEmphasis Emphasis = ENativeDesignEmphasis::Secondary, bool Clear = false)
	{
		FNativeDesignAction Args; Args.Label = Title; Args.Tag = ActionTag; Args.Emphasis = Emphasis;
		Args.IsEnabled = TAttribute<bool>::CreateLambda(MoveTemp(Enabled)); Args.OnClicked = FOnClicked::CreateSPLambda(this, [Click] { return Click(); });
		if (!Clear) return MakeNativeDesignAction(MoveTemp(Args));
		return MakeNativeDesignAction(MoveTemp(Args), SNew(STextBlock).Font(FNativeChatDesign::Get().LabelFont)
			.Text_Lambda([this] { return (bConfirmClear ? LOCTEXT("Confirm04a212", "Confirm") : LOCTEXT("Clear719ea3", "Clear")); }));
	}
	bool CanEdit() const { const auto M = Manager.Get(); return M && M->GetSettingsView().bLoaded && !M->GetStatus().bSettingsPending; }
	bool CanApply() const { const auto M = Manager.Get(); return CanEdit() && M && !M->GetStatus().bBusy; }
	void Dirty() { if (!bUpdating) { Draft->bDirty = true; bConfirmClear = false; RefreshState(); } }
	void SetError(const FString& Error) { SetError(FText::FromString(Error)); }
	void SetError(const FText& Error) { ErrorText->SetText(Error); Wake.Request(); }
	TSharedRef<SWidget> TextField(FText Title, FText Description, FName FieldTag, TSharedPtr<SEditableTextBox>& Field, TFunction<void(const FString&)> OnChange)
	{
		return Row(Title, Description, SNew(SBox).WidthOverride(140)
			[SAssignNew(Field, SEditableTextBox).Tag(FieldTag).Font(FNativeChatDesign::Get().BodyFont)
			.IsEnabled_Lambda([this] { return CanEdit(); }).OnTextChanged_Lambda([this, OnChange](const FText& Text) { if (!bUpdating) { OnChange(Text.ToString()); Dirty(); } })]);
	}
	TSharedRef<SWidget> Scope(FText Title, FText Description, bool ProjectIndex::FScope::*Field)
	{
		const TCHAR* StableName = Field == &ProjectIndex::FScope::bBlueprints ? TEXT("Blueprints") : Field == &ProjectIndex::FScope::bCppFiles ? TEXT("C++")
			: Field == &ProjectIndex::FScope::bAssets ? TEXT("Assets") : Field == &ProjectIndex::FScope::bLevels ? TEXT("Levels")
			: Field == &ProjectIndex::FScope::bConfig ? TEXT("Configuration") : TEXT("Documents");
		return Toggle(Title, Description, FName(*(FString(TEXT("NativeSettings.Indexing.Scope.")) + StableName)),
			[this, Field] { return Draft->Values.Scope.*Field; }, [this, Field](bool Value) { Draft->Values.Scope.*Field = Value; Dirty(); });
	}
	void LoadDraft(const ProjectIndex::FSettingsView& Values)
	{
		bUpdating = true; Draft->Values = Values; Draft->Dimensions = FString::FromInt(Values.Dimensions); Draft->bInitialized = true; Draft->bDirty = false;
		Endpoint->SetText(FText::FromString(Values.EndpointUrl)); Model->SetText(FText::FromString(Values.Model)); Dimensions->SetText(FText::FromString(Draft->Dimensions));
		Key->SetText(FText::GetEmpty()); bSecretDirty = bClearKey = false; bUpdating = false;
	}
	void RefreshState()
	{
		auto M = Manager.Get(); if (!M) { SetError(LOCTEXT("Indexinge55aec99d7", "Project indexing is unavailable.")); return; }
		const auto View = M->GetSettingsView(); const auto Status = M->GetStatus();
		if (Status.bBusy || LastSeenIndexTime != Status.LastIndexedAt || bLastSeenHasIndex != Status.bHasIndex) bConfirmClear = false;
		LastSeenIndexTime = Status.LastIndexedAt; bLastSeenHasIndex = Status.bHasIndex;
		if (!Draft->bInitialized && View.bLoaded) LoadDraft(View);
		else if (!Status.bBusy && (bApplyPending || bReloadPending))
		{
			if (View.Error.IsEmpty() && (bReloadPending || (View.SaveCompletionSerial > SubmittedSaveSerial && View.bLastSaveSucceeded))) LoadDraft(View);
			bApplyPending = bReloadPending = false;
		}
		else if (Draft->bInitialized && Endpoint->GetText().IsEmpty() && Model->GetText().IsEmpty())
		{
			bUpdating = true; Endpoint->SetText(FText::FromString(Draft->Values.EndpointUrl)); Model->SetText(FText::FromString(Draft->Values.Model)); Dimensions->SetText(FText::FromString(Draft->Dimensions)); bUpdating = false;
		}
        FFormatOrderedArguments Summary;
        Summary.Add(Status.Phase.IsEmpty() ? LOCTEXT("ReadyToConfigure", "Ready to configure") : FText::FromString(Status.Phase));
        if (Status.bBusy && !Status.bCanCancel) Summary.Add(LOCTEXT("FinishingOperation", "Finishing committed operation"));
        if (Status.TotalChunks > 0) Summary.Add(FText::Format(LOCTEXT("IndexedChunkCount", "{Indexed} / {Total} chunks · {Sources} source files"), FFormatNamedArguments{{TEXT("Indexed"), Status.IndexedChunks}, {TEXT("Total"), Status.TotalChunks}, {TEXT("Sources"), Status.SourceCount}}));
        if (Status.bHasIndex) Summary.Add(FText::Format(LOCTEXT("StoredIndexDimensions", "Stored index: {Model} · {Dimensions} dimensions"), FFormatNamedArguments{{TEXT("Model"), FText::FromString(Status.EmbeddingModel)}, {TEXT("Dimensions"), Status.EmbeddingDimensions}}));
        if (Draft->bDirty || bSecretDirty) Summary.Add(LOCTEXT("UnsavedIndexingDraft", "Unsaved draft"));
        StatusText->SetText(FText::Join(FText::AsCultureInvariant(TEXT(" · ")), Summary)); ErrorText->SetText(FText::FromString(Status.ErrorMessage.IsEmpty() ? View.Error : Status.ErrorMessage));
		KeyStatus->SetText((View.bHasOpenRouterKey && Draft->Values.Provider == TEXT("openrouter") ? LOCTEXT("UsesYourSavedOpenrouterProviderKeyda692b", "Uses your saved OpenRouter provider key.") : (View.bHasApiKey ? LOCTEXT("IndexingKeyIsSavedItsValueIsHiddencf7e04", "Indexing key is saved; its value is hidden.") : LOCTEXT("NoIndexingKeySavedLocalCustomEndpointsMayNotNeedOnea5dfa2", "No indexing key saved. Local custom endpoints may not need one."))));
		Wake.Request();
	}
	FReply Apply()
	{
		int32 Count = 0; if (!LexTryParseString(Count, *Draft->Dimensions) || Count < 1 || Count > ProjectIndex::MaxIndexDimensions) { SetError(LOCTEXT("Indexing5bf060a652", "Enter a whole number of dimensions between 1 and 16384.")); return FReply::Handled(); }
		ProjectIndex::FSettingsEdit Edit; Edit.Values = Draft->Values; Edit.Values.Dimensions = Count;
		Edit.NewKey = Key->GetText().ToString(); Edit.KeyChange = bClearKey ? ProjectIndex::EKeyChange::Clear : Edit.NewKey.IsEmpty() ? ProjectIndex::EKeyChange::Keep : ProjectIndex::EKeyChange::Replace;
		SubmittedSaveSerial = Manager.IsValid() ? Manager->GetSettingsView().SaveCompletionSerial : 0; bApplyPending = true; FString Error;
		if (auto M = Manager.Get()) if (!M->ApplySettings(MoveTemp(Edit), Error)) { bApplyPending = false; SetError(Error); }
		return FReply::Handled();
	}
	FReply Reload()
	{
		bReloadPending = true; FString Error;
		if (auto M = Manager.Get()) if (!M->ReloadSettings(Error)) { bReloadPending = false; SetError(Error); }
		return FReply::Handled();
	}
};
TSharedRef<SWidget> BuildNativeIndexingSettings(UProjectIndexManager* Manager, TSharedPtr<FNativeIndexingDraft> Draft)
{
	return SNew(SNativeIndexingSettings).Manager(Manager ? Manager : &UProjectIndexManager::Get()).Draft(Draft);
}
}

#undef LOCTEXT_NAMESPACE
