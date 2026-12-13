// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentExecutionSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "UserPreferencesSubsystem.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAgentExecutionSettings"

namespace NeoStackNativeChat
{
bool FNativeAgentInstructionDraft::Save(UUserPreferencesSubsystem* Preferences, FString& Error, const FString& Path)
{
	if (!Preferences) { Error = LOCTEXT("AgentPreferencesAreUnavailablea1244e", "Agent preferences are unavailable.").ToString(); return false; }
	if (!Preferences->SetAgentExecutionPreferenceChecked(TEXT("systemPromptAppend"), Text, Error, Path)) return false;
	Saved = Text; return true;
}

class SNativeAgentExecutionSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAgentExecutionSettings) : _Preferences(nullptr) {}
		SLATE_ARGUMENT(UUserPreferencesSubsystem*, Preferences)
		SLATE_ARGUMENT(FString, OverridePath)
		SLATE_ARGUMENT(TSharedPtr<FNativeAgentInstructionDraft>, InstructionDraft)
		SLATE_EVENT(FSimpleDelegate, OnBack)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Preferences = Args._Preferences ? Args._Preferences : UUserPreferencesSubsystem::Get();
		Path = Args._OverridePath;
		Draft = Args._InstructionDraft ? Args._InstructionDraft : MakeShared<FNativeAgentInstructionDraft>();
		if (const auto* P = Preferences.Get()) Draft->Observe(P->ACPSystemPromptAppend);
		Back = Args._OnBack;
		if (!Preferences.IsValid()) { StatusLabel = LOCTEXT("Execution2c9c1f7914", "Unavailable"); StatusDetail = LOCTEXT("Executiona1244e994d", "Agent preferences are unavailable."); }
		ChildSlot[SAssignNew(Body, SBox)];
		ShowSettings();
		if (auto* P = Preferences.Get()) Changed = P->OnPreferencesChanged.AddSP(this, &SNativeAgentExecutionSettings::Observe);
	}
	~SNativeAgentExecutionSettings()
	{
		if (auto* P = Preferences.Get()) P->OnPreferencesChanged.Remove(Changed);
		Wake.Stop();
	}
private:
	TSharedRef<SWidget> Action(const FText& Label, FName ActionTag, ENativeDesignEmphasis Emphasis, FOnClicked Click, TAttribute<bool> Enabled = true)
	{
		FNativeDesignAction Args; Args.Label = Label; Args.Tag = ActionTag;
		Args.Emphasis = Emphasis; Args.OnClicked = MoveTemp(Click); Args.IsEnabled = MoveTemp(Enabled);
		return MakeNativeDesignAction(MoveTemp(Args));
	}
	TSharedRef<SWidget> Details()
	{
		return MakeNativeDesignDetails(SNew(STextBlock).Font(FNativeChatDesign::Get().HelperFont).AutoWrapText(true)
			.Text_Lambda([this] { return FText::Format(LOCTEXT("ExecutionDetails", "Preferences apply across projects. Existing remote chats continue when remote sessions are disabled. A timeout of 0 is unlimited; timed-out operations may continue in the background. Changes apply to new calls. Open a new chat to use saved instructions consistently.{Status}"),
                FFormatNamedArguments{{TEXT("Status"), StatusDetail.IsEmpty() ? FText() : FText::Format(LOCTEXT("ExecutionStatusParagraph", "\n\n{Status}"), FFormatNamedArguments{{TEXT("Status"), StatusDetail}})}}); }), "NativeSettings.Agents.ExecutionDetails");
	}
	TSharedRef<SWidget> StatusLine()
	{
		return SAssignNew(Status, STextBlock).Tag("NativeSettings.Agents.ExecutionStatus")
			.Font(FNativeChatDesign::Get().HelperFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Text(StatusLabel).ToolTipText_Lambda([this] { return StatusDetail; });
	}
	void ShowSettings()
	{
		Editor.Reset();
		const auto& D = FNativeChatDesign::Get();
		FNativeDesignSwitch Remote; Remote.Label = LOCTEXT("RemoteSessionsf12f66", "Remote sessions"); Remote.Tag = "NativeSettings.Agents.Remote";
		Remote.IsEnabled = TAttribute<bool>::CreateLambda([this] { return Preferences.IsValid(); });
		Remote.IsChecked = TAttribute<ECheckBoxState>::CreateLambda([this] { const auto* P = Preferences.Get(); return P && P->bAcceptRemoteSessions ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; });
		Remote.OnChanged = FOnCheckStateChanged::CreateSPLambda(this, [this](ECheckBoxState Value) { SaveImmediate(TEXT("acceptRemoteSessions"), Value == ECheckBoxState::Checked ? TEXT("true") : TEXT("false")); });
		auto Timeout = SNew(SNumericEntryBox<int32>).Tag("NativeSettings.Agents.ToolTimeout")
			.MinDesiredValueWidth(48).MinValue(0).MaxValue(600).AllowSpin(false)
			.IsEnabled_Lambda([this] { return Preferences.IsValid(); })
			.Value_Lambda([this]() -> TOptional<int32> { const auto* P = Preferences.Get(); return P ? TOptional<int32>(P->ToolExecutionTimeoutSeconds) : TOptional<int32>(); })
			.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type) { SaveImmediate(TEXT("toolTimeout"), FString::FromInt(Value)); });
		Body->SetContent(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,D.SectionGap)[MakeNativeDesignHeading(LOCTEXT("AgentExecutione86edc", "Agent execution"))]
		+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignGroup({
			MakeNativeDesignSettingRow(LOCTEXT("RemoteSessionsf12f66", "Remote sessions"), LOCTEXT("AcceptChatsFromMobileAndWeb2c8f4a", "Accept chats from mobile and web"), MakeNativeDesignSwitch(MoveTemp(Remote)), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("ToolTimeout69b97a", "Tool timeout"), LOCTEXT("SecondsBeforeACallTimesOutcfd436", "Seconds before a call times out"), Timeout, ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal),
			MakeNativeDesignSettingRow(LOCTEXT("Instructionsed58f2", "Instructions"), LOCTEXT("GuideHowAgentsWorkba9d2a", "Guide how agents work"), Action(LOCTEXT("Execution5301648dcf", "Edit"), "NativeSettings.Agents.EditInstructions", ENativeDesignEmphasis::Primary,
				FOnClicked::CreateSP(this, &SNativeAgentExecutionSettings::OpenEditor)), ENativeDesignIcon::None, ENativeDesignSettingLayout::SingleLineHorizontal) })]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[StatusLine()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[Details()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[Action(LOCTEXT("Executionb52b36b726", "Back"), "NativeSettings.Agents.Back", ENativeDesignEmphasis::Quiet,
			FOnClicked::CreateSPLambda(this, [this] { Back.ExecuteIfBound(); return FReply::Handled(); }))]);
	}
	FReply OpenEditor()
	{
		const auto& D = FNativeChatDesign::Get();
		Body->SetContent(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[MakeNativeDesignHeading(LOCTEXT("AgentInstructions07101b", "Agent instructions"))]
		+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(Editor, SMultiLineEditableTextBox).Tag("NativeSettings.Agents.Instructions")
			.Font(FNativeChatStyle::Get().CodeFont).AutoWrapText(true).Text(FText::FromString(Draft->Text))
			.IsReadOnly_Lambda([this] { return !Preferences.IsValid(); })
			.OnTextChanged_Lambda([this](const FText& Value) { Draft->Text = Value.ToString(); })]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)[SNew(STextBlock).Font(D.HelperFont)
			.Text_Lambda([this] { return (Draft->IsDirty() ? LOCTEXT("Unsaved2ab06e", "Unsaved") : LOCTEXT("Savedc0ae8f", "Saved")); })]
		+ SVerticalBox::Slot().AutoHeight()[StatusLine()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)[Details()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,12,0,0)[MakeNativeDesignActionGroup(
			Action(LOCTEXT("Executionb52b36b726", "Back"), "NativeSettings.Agents.InstructionsBack", ENativeDesignEmphasis::Quiet,
				FOnClicked::CreateSPLambda(this, [this] { ShowSettings(); return FReply::Handled(); })),
			Action(LOCTEXT("Executioncce7155371", "Reload"), "NativeSettings.Agents.Reload", ENativeDesignEmphasis::Secondary,
				FOnClicked::CreateSPLambda(this, [this] { Reload(); return FReply::Handled(); })),
			Action(LOCTEXT("Executionefc007a393", "Save"), "NativeSettings.Agents.Save", ENativeDesignEmphasis::Primary,
				FOnClicked::CreateSPLambda(this, [this] { FString Error; bSaving = true; const bool Ok = Draft->Save(Preferences.Get(), Error, Path); bSaving = false;
					SetStatus(Ok ? LOCTEXT("Executionc0ae8f6ea8", "Saved") : LOCTEXT("Execution0a44446762", "Save failed"), FText::FromString(Error)); return FReply::Handled(); }),
				TAttribute<bool>::CreateLambda([this] { return Preferences.IsValid() && Draft->IsDirty(); })))]);
		Wake.Request(); return FReply::Handled();
	}
	void SetStatus(const FText& Label, const FText& Detail = FText())
	{
		StatusLabel = Label; StatusDetail = Detail; if (Status) Status->SetText(Label); Wake.Request();
	}
	void Observe()
	{
		if (!bSaving)
			if (auto* P = Preferences.Get())
			{
				const FString Before = Draft->Text; Draft->Observe(P->ACPSystemPromptAppend);
				if (Editor && Draft->Text != Before) Editor->SetText(FText::FromString(Draft->Text));
			}
		Wake.Request();
	}
	void SaveImmediate(const FString& Key, const FString& Value)
	{
		FString Error; auto* P = Preferences.Get();
		const bool Ok = P && P->SetAgentExecutionPreferenceChecked(Key, Value, Error, Path);
		SetStatus(Ok ? LOCTEXT("Executionc0ae8f6ea8", "Saved") : LOCTEXT("Execution0a44446762", "Save failed"), Error.IsEmpty() && !P ? LOCTEXT("Executiona1244e994d", "Agent preferences are unavailable.") : FText::FromString(Error));
	}
	void Reload()
	{
		FString Error; auto* P = Preferences.Get();
		if (!P || !P->LoadPreferencesChecked(Error, Path)) { SetStatus(LOCTEXT("Execution8f3e59315c", "Reload failed"), Error.IsEmpty() ? LOCTEXT("Executiona1244e994d", "Agent preferences are unavailable.") : FText::FromString(Error)); return; }
		Observe(); SetStatus(Draft->IsDirty() ? LOCTEXT("Execution6eb42320d1", "Reloaded · draft retained") : LOCTEXT("Executionecf091f7f2", "Reloaded"));
	}
	TWeakObjectPtr<UUserPreferencesSubsystem> Preferences;
	FSimpleDelegate Back; TSharedPtr<SBox> Body; FText StatusLabel, StatusDetail;
	FString Path; TSharedPtr<FNativeAgentInstructionDraft> Draft; bool bSaving = false;
	TSharedPtr<SMultiLineEditableTextBox> Editor; TSharedPtr<STextBlock> Status;
	FDelegateHandle Changed; FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeAgentExecutionSettings(FSimpleDelegate OnBack, UUserPreferencesSubsystem* Preferences, const FString& OverridePath,
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft)
{
	return SNew(SNativeAgentExecutionSettings).OnBack(OnBack).Preferences(Preferences).OverridePath(OverridePath).InstructionDraft(InstructionDraft);
}
}

#undef LOCTEXT_NAMESPACE
