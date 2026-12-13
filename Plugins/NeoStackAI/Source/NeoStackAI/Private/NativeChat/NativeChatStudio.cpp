// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatStudio.h"
#include "NeoStackUrl.h"
#include "NativeChat/NativeChatStudioModel.h"
#include "NativeChat/NativeChatStudioFileInput.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NativeChatStudio"
namespace NeoStackNativeChat
{
class SNativeChatStudio final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatStudio) : _ObserveAccount(true) {}
		SLATE_ARGUMENT(TSharedPtr<FNativeStudioState>, State)
		SLATE_ARGUMENT(bool, ObserveAccount)
		SLATE_EVENT(FSimpleDelegate, OpenAccount)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		State = Args._State ? Args._State : MakeShared<FNativeStudioState>(MakeNativeStudioService());
		OpenAccount = Args._OpenAccount; const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(12)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(12,8))
			+ SWrapBox::Slot()[SNew(STextBlock).Text(LOCTEXT("Title", "Studio")).Font(FNativeChatStyle::Font(13,true))]
			+ SWrapBox::Slot()[SNew(SBox).MinDesiredHeight(28)[SNew(SButton).Tag("NativeStudio.Refresh").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,4))
				.Text(LOCTEXT("Refresh", "Refresh")).ToolTipText(LOCTEXT("RefreshTip", "Reload models and the latest 50 generation jobs."))
				.IsEnabled_Lambda([this] { return State->IsActive() && !State->IsLoading(); })
				.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); State->Refresh(); return FReply::Handled(); })]]
			+ SWrapBox::Slot()[SNew(SBox).MinDesiredHeight(28)[SNew(SButton).Tag("NativeStudio.Account").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,4))
				.Text(LOCTEXT("Account", "Account & usage")).IsEnabled(OpenAccount.IsBound())
				.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); OpenAccount.ExecuteIfBound(); return FReply::Handled(); })]]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,6,0,10)[SNew(STextBlock).Font(Style.BodyFont).AutoWrapText(true)
			.Text(LOCTEXT("Durable", "Create images, 3D assets, and audio with NeoStack Cloud. Submitted jobs continue when you leave Studio."))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[SNew(SBox).MaxDesiredHeight(96)
			[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Status, STextBlock).Tag("NativeStudio.Status").Font(Style.BodyFont).AutoWrapText(true)]]]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ModelPicker, SComboBox<TSharedPtr<FNativeStudioModel>>).Tag("NativeStudio.Model")
			.OptionsSource(&Models).MaxListHeight(320).IsEnabled_Lambda([this] { return !State->IsSubmitting() && !Models.IsEmpty(); })
			.OnGenerateWidget_Lambda([](TSharedPtr<FNativeStudioModel> Model) { return SNew(STextBlock).Font(FNativeChatStyle::Get().BodyFont)
				.Text(FText::FromString(Model->Name + TEXT(" · ") + Model->Kind)).AutoWrapText(true); })
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeStudioModel> Model, ESelectInfo::Type) { if (!bUpdatingModels && Model) State->SelectModel(Model->Id); })
			[SNew(STextBlock).Font(Style.StrongFont).AutoWrapText(true).Text_Lambda([this] { const auto Model = State->SelectedModel();
				return Model ? FText::FromString(Model->Name) : LOCTEXT("ChooseModel", "Choose a model…"); })]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SNew(SBox).MaxDesiredHeight_Lambda([this]
			{ const auto Size = GetCachedGeometry().GetLocalSize(); return FMath::Clamp(Size.Y * (Size.X < 480 ? 0.26f : 0.42f), 80.f, 320.f); })
			[SAssignNew(FormScroll, SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot()[SAssignNew(Form, SVerticalBox).IsEnabled_Lambda([this] { return !State->IsSubmitting(); })]]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[SNew(SBox).MinDesiredHeight(34)
			[SNew(SButton).Tag("NativeStudio.Generate").ButtonStyle(&Style.SendButton).ContentPadding(FMargin(12,7))
				.IsEnabled_Lambda([this] { return State->IsActive() && State->SelectedModel().IsValid() && !State->IsSubmitting() && !State->IsReadingLocalFile(); })
				.Text_Lambda([this] { return State->IsSubmitting() ? LOCTEXT("Submitting", "Submitting…") : LOCTEXT("Generate", "Generate"); })
				.ToolTipText(LOCTEXT("GenerateTip", "Submit this generation using your NeoStack Cloud account."))
				.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); State->Submit(); return FReply::Handled(); })]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,6)[SAssignNew(JobsHeading, STextBlock).Font(Style.StrongFont)]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(EmptyJobs, STextBlock).Font(Style.BodyFont).AutoWrapText(true)
			.Text(LOCTEXT("NoJobs", "No jobs to show. Choose a model and describe what you want to create."))]
		+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(JobList, SListView<TSharedPtr<FNativeStudioJob>>).Tag("NativeStudio.Jobs")
			.ListItemsSource(&Jobs).ListViewStyle(&Style.TranscriptList).SelectionMode(ESelectionMode::None)
			.OnGenerateRow(this, &SNativeChatStudio::JobRow)]
		]];
		State->OnChanged.AddSP(this, &SNativeChatStudio::RefreshView);
		if (Args._ObserveAccount)
		{
			Auth = &FNeoStackAIModule::GetAuthManager(); Auth->OnStateChanged.AddSP(this, &SNativeChatStudio::AccountChanged);
			AccountChanged();
		}
		RefreshView();
	}
	~SNativeChatStudio() { Shutdown(); }
	void SetActive(bool bActive) { if (!bStopped) State->SetActive(bActive); }
	void Shutdown()
	{
		if (bStopped) return; bStopped = true;
		StopPolling(); Wake.Stop(); if (Auth) Auth->OnStateChanged.RemoveAll(this); Auth = nullptr;
		State->OnChanged.RemoveAll(this); State->Shutdown();
	}
private:
	void AccountChanged()
	{
		if (bStopped || !Auth) return;
		const auto& Account = Auth->GetState();
		State->SetAccountScope(FString::Printf(TEXT("%d:%s:%s"), int32(Account.Status), *Account.User.Id, *Account.OrganizationId));
	}
	void StopPolling() { if (const auto Timer = PollTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef()); PollTimer.Reset(); }
	EActiveTimerReturnType Poll(double, float)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped || !State->NeedsPolling()) { PollTimer.Reset(); return EActiveTimerReturnType::Stop; }
		State->Poll(); return !bStopped && State->NeedsPolling() ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
	}
	void RefreshView()
	{
		if (bStopped) return;
		const auto KeepAlive = SharedThis(this); const auto Selected = State->SelectedModel(); const FString SelectedId = Selected ? Selected->Id : FString();
		const bool bCatalogChanged = ModelRevision != State->GetModelRevision();
		if (bCatalogChanged)
		{
			ModelRevision = State->GetModelRevision(); Models = State->GetModels(); bUpdatingModels = true;
			ModelPicker->RefreshOptions(); ModelPicker->SetSelectedItem(Selected); bUpdatingModels = false;
		}
		if (bCatalogChanged || SelectedId != FormModel || (bWasSubmitting && !State->IsSubmitting() && State->GetError().IsEmpty()))
		{ FormModel = SelectedId; BuildForm(Selected); }
		bWasSubmitting = State->IsSubmitting();
		if (JobRevision != State->GetJobRevision())
		{ JobRevision = State->GetJobRevision(); Jobs = State->GetJobs(); JobList->RequestListRefresh(); }
		int32 Active = 0; for (const auto& Job : Jobs) if (Job->IsActive()) ++Active;
		JobsHeading->SetText(FText::Format(LOCTEXT("Jobs", "Background jobs · {0} active · {1} recent"), FText::AsNumber(Active), FText::AsNumber(Jobs.Num())));
		EmptyJobs->SetVisibility(Jobs.IsEmpty() && !State->IsLoading() ? EVisibility::Visible : EVisibility::Collapsed);
		FText Message = State->GetError();
		if (Message.IsEmpty()) Message = !LocalError.IsEmpty() ? FText::FromString(LocalError) : State->IsLoading() ? LOCTEXT("StudioStatus0", "Loading Studio…") : State->GetNotice();
		if (Message.IsEmpty() && Models.IsEmpty()) Message = LOCTEXT("StudioStatus1", "No Studio models are available. Open Account & usage, or try Refresh.");
		Status->SetText(Message); Status->SetVisibility(Message.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		if (State->NeedsPolling()) { if (!PollTimer.IsValid()) PollTimer = RegisterActiveTimer(3.f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeChatStudio::Poll)); }
		else StopPolling();
		Wake.Request();
	}
	void BuildForm(const TSharedPtr<FNativeStudioModel>& Model)
	{
		State->InvalidateFileControls();
		Form->ClearChildren(); if (!Model) return;
		const auto& Style = FNativeChatStyle::Get();
		Form->AddSlot().AutoHeight().Padding(0,0,0,10)[SNew(STextBlock).Text(FText::FromString(Model->Description)).Font(Style.BodyFont).AutoWrapText(true)];
		const TWeakPtr<FNativeStudioState> Weak = State;
		const FString ModelId = Model->Id;
		auto VerifyLength = [](const FText& Value, FText& Error)
		{
			if (Value.ToString().Len() <= 16384) return true;
			Error = LOCTEXT("InputLimit", "Use at most 16,384 characters in this field."); return false;
		};
		for (const auto& Source : Model->Fields)
		{
			const auto Field = MakeShared<FNativeStudioField>(Source);
			const FText Label = FText::FromString(Field->Name.Replace(TEXT("_"), TEXT(" ")) + (Field->bRequired ? TEXT(" *") : TEXT("")));
			Form->AddSlot().AutoHeight().Padding(0,4,0,3)[SNew(STextBlock).Text(Label).Font(Style.StrongFont)];
			if (!Field->Description.IsEmpty()) Form->AddSlot().AutoHeight().Padding(0,0,0,4)[SNew(STextBlock).Text(FText::FromString(Field->Description)).Font(Style.BodyFont).AutoWrapText(true)];
			TSharedPtr<SWidget> Input;
			const FName FieldTag(*(TEXT("NativeStudio.Field.") + Field->Name));
			if (NativeStudioFileKind(ModelId, Field->Name, Field->Type) != ENativeStudioFileKind::None)
				Input = BuildNativeStudioFileInput(State.ToSharedRef(), ModelId, *Field);
			else if (!Field->Options.IsEmpty())
			{
				TSharedPtr<FString> Initial; for (const auto& Option : Field->Options) if (*Option == State->Value(*Field)) Initial = Option;
				Input = SNew(SComboBox<TSharedPtr<FString>>).Tag(FieldTag).AccessibleText(Label).OptionsSource(&Field->Options).InitiallySelectedItem(Initial)
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> Option) { return SNew(STextBlock).Text(FText::FromString(*Option)).Font(FNativeChatStyle::Get().BodyFont); })
					.OnSelectionChanged_Lambda([Weak, Field, ModelId](TSharedPtr<FString> Option, ESelectInfo::Type) { if (auto Pinned = Weak.Pin()) if (Option && Pinned->SelectedModel() && Pinned->SelectedModel()->Id == ModelId) Pinned->SetValue(Field->Name, *Option); })
					[SNew(STextBlock).Font(Style.BodyFont).Text_Lambda([Weak, Field] { const auto Pinned = Weak.Pin(); const FString Value = Pinned ? Pinned->Value(*Field) : FString(); return Value.IsEmpty() ? LOCTEXT("ChooseOption", "Choose…") : FText::FromString(Value); })];
			}
			else if (Field->Type == TEXT("boolean"))
				Input = SNew(SCheckBox).Tag(FieldTag).AccessibleText(Label)
					.IsChecked_Lambda([Weak, Field] { const auto Pinned = Weak.Pin(); return Pinned && Pinned->Value(*Field) == TEXT("true") ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([Weak, Field, ModelId](ECheckBoxState Value) { if (auto Pinned = Weak.Pin()) if (Pinned->SelectedModel() && Pinned->SelectedModel()->Id == ModelId) Pinned->SetValue(Field->Name, Value == ECheckBoxState::Checked ? TEXT("true") : TEXT("false")); })
					[SNew(STextBlock).Text(LOCTEXT("Enabled", "Enabled")).Font(Style.BodyFont)];
			else if (Field->bMultiline || Field->Type == TEXT("string_array"))
				Input = SNew(SBox).MinDesiredHeight(72)[SNew(SMultiLineEditableTextBox).Tag(FieldTag).AccessibleText(Label).AutoWrapText(true).Font(Style.BodyFont)
					.Text(FText::FromString(State->Value(*Field))).HintText(Field->Type == TEXT("string_array") ? LOCTEXT("OnePerLine", "One URL per line") : FText())
					.OnVerifyTextChanged_Lambda(VerifyLength)
					.OnTextChanged_Lambda([Weak, Field, ModelId](const FText& Value) { if (auto Pinned = Weak.Pin()) if (Pinned->SelectedModel() && Pinned->SelectedModel()->Id == ModelId) Pinned->SetValue(Field->Name, Value.ToString()); })];
			else
				Input = SNew(SEditableTextBox).Tag(FieldTag).AccessibleText(Label).Font(Style.BodyFont).Text(FText::FromString(State->Value(*Field)))
					.OnVerifyTextChanged_Lambda(VerifyLength)
					.OnTextChanged_Lambda([Weak, Field, ModelId](const FText& Value) { if (auto Pinned = Weak.Pin()) if (Pinned->SelectedModel() && Pinned->SelectedModel()->Id == ModelId) Pinned->SetValue(Field->Name, Value.ToString()); });
			Form->AddSlot().AutoHeight().Padding(0,0,4,8)[Input.ToSharedRef()];
		}
	}
	TSharedRef<ITableRow> JobRow(TSharedPtr<FNativeStudioJob> Job, const TSharedRef<STableViewBase>& Owner)
	{
		const auto& Style = FNativeChatStyle::Get(); FString Name = Job->Model;
		for (const auto& Model : Models) if (Model->Id == Job->Model) { Name = Model->Name; break; }
		const FText JobState = Job->Status == TEXT("submitting") ? LOCTEXT("JobSubmitting", "Submitting")
			: Job->Status == TEXT("queued") ? LOCTEXT("JobQueued", "Queued")
			: Job->Status == TEXT("running") ? LOCTEXT("JobRunning", "Running")
			: Job->Status == TEXT("succeeded") ? LOCTEXT("JobSucceeded", "Succeeded")
			: Job->Status == TEXT("failed") ? LOCTEXT("JobFailed", "Failed")
			: Job->Status == TEXT("cancelled") ? LOCTEXT("JobCancelled", "Cancelled") : FText::FromString(Job->Status);
		FFormatOrderedArguments Details{Job->Stage.IsEmpty() ? JobState : FText::FromString(Job->Stage)};
		if (Job->QueuePosition.IsSet() && Job->Status == TEXT("queued")) Details.Add(FText::Format(LOCTEXT("JobQueue", "Queue position {Position}"), FFormatNamedArguments{{TEXT("Position"), Job->QueuePosition.GetValue()}}));
		if (Job->Progress.IsSet() && Job->IsActive())
		{
			FNumberFormattingOptions Format; Format.SetMaximumFractionalDigits(0);
			Details.Add(FText::AsPercent(Job->Progress.GetValue() / 100.0, &Format));
		}
		const FText Stage = FText::Join(FText::AsCultureInvariant(TEXT(" · ")), Details);
		auto Content = SNew(SVerticalBox);
		Content->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Name)).Font(Style.StrongFont).AutoWrapText(true)];
		Content->AddSlot().AutoHeight().Padding(0,3)[SNew(STextBlock).Text(Stage).Font(Style.BodyFont).AutoWrapText(true)];
		if (Job->IsActive() && Job->Progress.IsSet()) Content->AddSlot().AutoHeight().Padding(0,2,0,6)[SNew(SProgressBar).Percent(Job->Progress.GetValue() / 100.f)];
		if (!Job->Error.IsEmpty()) Content->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Job->Error)).Font(Style.BodyFont).AutoWrapText(true)];
		if (!Job->LatestLog.IsEmpty()) Content->AddSlot().AutoHeight().Padding(0,3)[SNew(STextBlock).Text(FText::FromString(Job->LatestLog)).Font(Style.BodyFont).AutoWrapText(true)];
		if (Job->Status == TEXT("succeeded") && !Job->ResultText.IsEmpty())
		{
			Content->AddSlot().AutoHeight().Padding(0,4)[SNew(SBox).MaxDesiredHeight(120)
				[SNew(SMultiLineEditableTextBox).Tag(FName(*(TEXT("NativeStudio.Text.") + Job->Id)))
					.Text(FText::FromString(Job->ResultText)).IsReadOnly(true).AutoWrapText(true).Font(Style.BodyFont)
					.AccessibleText(LOCTEXT("TextResult", "Text result"))]];
			if (Job->bResultTextTruncated) Content->AddSlot().AutoHeight().Padding(0,3)
				[SNew(STextBlock).Tag(FName(*(TEXT("NativeStudio.TextTruncated.") + Job->Id))).Font(Style.BodyFont).AutoWrapText(true)
					.Text(LOCTEXT("TextTruncated", "Text result truncated. Up to 32,768 characters are shown and copied."))];
		}
		auto Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8,4));
		if (Job->IsActive()) Actions->AddSlot()[SNew(SButton).Tag(FName(*(TEXT("NativeStudio.Cancel.") + Job->Id))).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5))
			.Text(LOCTEXT("CancelJob", "Cancel job")).IsEnabled_Lambda([this, Job] { return State->CanCancel(*Job); })
			.ToolTipText(LOCTEXT("CancelTip", "Ask NeoStack Cloud to cancel this job. Its reported status remains authoritative."))
			.OnClicked_Lambda([this, Id = Job->Id] { const auto KeepAlive = SharedThis(this); State->Cancel(Id); return FReply::Handled(); })];
		if (Job->Status == TEXT("succeeded")) for (int32 I = 0; I < Job->Results.Num(); ++I)
		{
			const FString Url = Job->Results[I];
			Actions->AddSlot()[SNew(SButton).Tag(FName(*(FString::Printf(TEXT("NativeStudio.Result.%s.%d"), *Job->Id, I))))
				.ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5)).Text(FText::Format(LOCTEXT("Result", "Open result {0}"), FText::AsNumber(I + 1)))
				.ToolTipText(FText::FromString(Url)).OnClicked_Lambda([this, Url, Id = Job->Id]
				{ const auto KeepAlive = SharedThis(this); LocalError.Reset(); if (State->HasResult(Id, Url)) NeoStackUrl::Open(Url, &LocalError); RefreshView(); return FReply::Handled(); })];
		}
		if (Job->Status == TEXT("succeeded") && !Job->ResultText.IsEmpty())
			Actions->AddSlot()[SNew(SButton).Tag(FName(*(TEXT("NativeStudio.CopyText.") + Job->Id)))
				.ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5)).Text(LOCTEXT("CopyText", "Copy text result"))
				.ToolTipText(LOCTEXT("CopyTextTip", "Copy the displayed text from this completed job."))
				.OnClicked_Lambda([this, Job] { const auto KeepAlive = SharedThis(this);
					if (State->HasTextResult(Job->Id, Job->ResultText)) FPlatformApplicationMisc::ClipboardCopy(*Job->ResultText); return FReply::Handled(); })];
		Actions->AddSlot()[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5)).Text(LOCTEXT("CopyJob", "Copy job ID"))
			.ToolTipText(FText::FromString(Job->Id)).OnClicked_Lambda([Id = Job->Id] { FPlatformApplicationMisc::ClipboardCopy(*Id); return FReply::Handled(); })];
		Content->AddSlot().AutoHeight().Padding(0,4)[Actions];
		return SNew(STableRow<TSharedPtr<FNativeStudioJob>>, Owner).Style(&Style.TranscriptRow).Padding(FMargin(0,5))
			[SNew(SBorder).BorderImage(&Style.UserMessage).Padding(10)[Content]];
	}
	TSharedPtr<FNativeStudioState> State;
	TSharedPtr<SComboBox<TSharedPtr<FNativeStudioModel>>> ModelPicker;
	TArray<TSharedPtr<FNativeStudioModel>> Models;
	TArray<TSharedPtr<FNativeStudioJob>> Jobs;
	TSharedPtr<SListView<TSharedPtr<FNativeStudioJob>>> JobList;
	TSharedPtr<SVerticalBox> Form;
	TSharedPtr<SScrollBox> FormScroll;
	TSharedPtr<STextBlock> Status, JobsHeading, EmptyJobs;
	FSimpleDelegate OpenAccount;
	FNeoStackAuthManager* Auth = nullptr;
	TWeakPtr<FActiveTimerHandle> PollTimer;
	FNativeSettingsWake Wake{*this};
	FString FormModel, LocalError;
	uint64 ModelRevision = MAX_uint64, JobRevision = MAX_uint64;
	bool bUpdatingModels = false, bStopped = false, bWasSubmitting = false;
};
TSharedRef<SWidget> BuildNativeChatStudio(FSimpleDelegate OpenAccount) { return SNew(SNativeChatStudio).OpenAccount(MoveTemp(OpenAccount)); }
void SetNativeChatStudioActive(const TSharedRef<SWidget>& Widget, bool bActive) { StaticCastSharedRef<SNativeChatStudio>(Widget)->SetActive(bActive); }
void ShutdownNativeChatStudio(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatStudio>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatStudioForTest(const TSharedRef<FNativeStudioState>& State, FSimpleDelegate OpenAccount)
{ return SNew(SNativeChatStudio).State(State).ObserveAccount(false).OpenAccount(MoveTemp(OpenAccount)); }
#endif
}
#undef LOCTEXT_NAMESPACE
