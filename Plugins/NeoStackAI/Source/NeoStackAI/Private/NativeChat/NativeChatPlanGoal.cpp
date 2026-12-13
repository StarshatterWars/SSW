// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPlanGoal.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatPlanGoal"

namespace NeoStackNativeChat
{
namespace
{
using FNativePlanGoalState = FRuntimeHostSessionBridge::FPlanGoalState;
bool SameEntries(const TArray<FACPPlanEntry>& A, const TArray<FACPPlanEntry>& B)
{
	if (A.Num() != B.Num()) return false;
	for (int32 I = 0; I < A.Num(); ++I)
		if (A[I].Content != B[I].Content || A[I].ActiveForm != B[I].ActiveForm
			|| A[I].Status != B[I].Status || A[I].Priority != B[I].Priority) return false;
	return true;
}
bool SameView(const FNativePlanGoalView& A, const FNativePlanGoalView& B)
{
	return A.Summary.EqualTo(B.Summary) && A.GoalDetail.EqualTo(B.GoalDetail) && A.Feedback == B.Feedback
		&& A.bVisible == B.bVisible && A.bCanPause == B.bCanPause && A.bCanClear == B.bCanClear
		&& A.bPending == B.bPending && A.bTruncated == B.bTruncated && SameEntries(A.Entries, B.Entries);
}
}

FNativePlanGoalView FormatNativePlanGoal(const FNativePlanGoalState& State, const FString& ProviderId, bool bRuntimeReady)
{
	FNativePlanGoalView View;
	View.bPending = State.IsControlPending();
	View.bCanPause = bRuntimeReady && FRuntimeHostSessionBridge::IsGoalControlSupported(ProviderId, State, TEXT("pause"));
	View.bCanClear = bRuntimeReady && FRuntimeHostSessionBridge::IsGoalControlSupported(ProviderId, State, TEXT("clear"));
	View.Feedback = State.ControlMessage.Left(1200);
	View.bTruncated = State.bPlanTruncated || State.Plan.Entries.Num() > FNativePlanGoalState::MaxPlanEntries;
	int32 Completed = 0, Active = INDEX_NONE;
	for (int32 I = 0; I < FMath::Min(State.Plan.Entries.Num(), FNativePlanGoalState::MaxPlanEntries); ++I)
	{
		const auto& Source = State.Plan.Entries[I];
		auto& Entry = View.Entries.AddDefaulted_GetRef();
		Entry.Content = Source.Content.Left(FNativePlanGoalState::MaxPlanText); Entry.ActiveForm = Source.ActiveForm.Left(FNativePlanGoalState::MaxPlanText);
		Entry.Priority = Source.Priority; Entry.Status = Source.Status;
		View.bTruncated |= Source.Content.Len() > Entry.Content.Len() || Source.ActiveForm.Len() > Entry.ActiveForm.Len();
		Completed += Entry.Status == EACPPlanEntryStatus::Completed ? 1 : 0;
		if (Active == INDEX_NONE && Entry.Status == EACPPlanEntryStatus::InProgress) Active = I;
	}
    FFormatOrderedArguments SummaryParts;
    if (State.bHasGoal)
    {
        const FText Status = State.Status.IsEmpty() ? LOCTEXT("UnknownGoalStatus", "status unavailable") : FText::FromString(State.Status.Left(64));
        SummaryParts.Add(FText::Format(State.bGoalFromHistory ? LOCTEXT("HistoricalGoal", "Last reported goal: {Status}") : LOCTEXT("CurrentGoal", "Goal {Status}"), FFormatNamedArguments{{TEXT("Status"), Status}}));
        FFormatOrderedArguments Details;
        Details.Add(FText::FromString(State.Objective.Left(FNativePlanGoalState::MaxGoalText)));
        if (State.bGoalTextTruncated) Details.Add(LOCTEXT("ShortenedGoal", "[Goal text shortened for this view]"));
        FNumberFormattingOptions WholeNumber; WholeNumber.SetMaximumFractionalDigits(0);
        if (State.TokenBudget && FMath::IsFinite(*State.TokenBudget) && *State.TokenBudget >= 0)
            Details.Add(FText::Format(LOCTEXT("GoalBudget", "Token budget: {Budget}"), FFormatNamedArguments{{TEXT("Budget"), FText::AsNumber(*State.TokenBudget, &WholeNumber)}}));
        if (State.TimeUsedSeconds && FMath::IsFinite(*State.TimeUsedSeconds) && *State.TimeUsedSeconds >= 0)
            Details.Add(FText::Format(LOCTEXT("GoalTime", "Agent-reported active time: {Seconds} s"), FFormatNamedArguments{{TEXT("Seconds"), FText::AsNumber(*State.TimeUsedSeconds, &WholeNumber)}}));
        if (State.bGoalFromHistory) Details.Add(LOCTEXT("HistoricalGoalNotice", "From saved history. Waiting for the agent to report its current goal."));
        else if (!FRuntimeHostSessionBridge::IsGoalControlSupported(ProviderId, State, TEXT("clear")))
            Details.Add(LOCTEXT("UnsupportedGoalControls", "Goal controls are not available for this agent's reported goal."));
        else if (!bRuntimeReady) Details.Add(LOCTEXT("ReconnectForGoal", "Reconnect this chat to control its goal."));
        View.GoalDetail = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Details);
    }
    if (!View.Entries.IsEmpty())
    {
        SummaryParts.Add(View.bTruncated
            ? FText::Format(LOCTEXT("ShownPlanCount", "Plan: {Count} shown"), FFormatNamedArguments{{TEXT("Count"), View.Entries.Num()}})
            : FText::Format(LOCTEXT("PlanProgress", "Plan {Completed}/{Count}"), FFormatNamedArguments{{TEXT("Completed"), Completed}, {TEXT("Count"), View.Entries.Num()}}));
        if (Active != INDEX_NONE)
        {
            const auto& Entry = View.Entries[Active];
            SummaryParts.Add(FText::FromString((Entry.ActiveForm.IsEmpty() ? Entry.Content : Entry.ActiveForm).Left(160)));
        }
        else SummaryParts.Add(!View.bTruncated && Completed == View.Entries.Num() ? LOCTEXT("PlanComplete", "Complete") : LOCTEXT("PlanPending", "Steps pending"));
    }
    else if (State.bHasGoal) SummaryParts.Add(FText::FromString(State.Objective.Left(160)));
    View.Summary = FText::Join(FText::AsCultureInvariant(TEXT("  ·  ")), SummaryParts);
    if (View.bPending) View.Summary = FText::Format(LOCTEXT("PendingGoalSummary", "Waiting for goal confirmation  ·  {Summary}"), FFormatNamedArguments{{TEXT("Summary"), View.Summary}});
    else if (State.ControlState == FRuntimeHostSessionBridge::EGoalControlState::Failed) View.Summary = FText::Format(LOCTEXT("FailedGoalSummary", "Goal action not confirmed  ·  {Summary}"), FFormatNamedArguments{{TEXT("Summary"), View.Summary}});
	if (View.Summary.IsEmpty() && !View.Feedback.IsEmpty()) View.Summary = FText::FromString(View.Feedback.Left(160));
	View.bVisible = State.bHasGoal || !View.Entries.IsEmpty() || !View.Feedback.IsEmpty();
	return View;
}

class SNativePlanGoal final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativePlanGoal) {} SLATE_END_ARGS()
	void Construct(const FArguments&)
	{
		const auto& Style = FNativeChatStyle::Get();
		SetVisibility(EVisibility::Collapsed);
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(FMargin(4, 2))
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(4, 3))
					.Tag("NativeChat.PlanGoal.Expand").ToolTipText(LOCTEXT("ShowPlanAndGoalDetailsa2808b", "Show plan and goal details"))
					.OnClicked_Lambda([this] { SetExpanded(!bExpanded); return FReply::Handled(); })
					[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
						[SAssignNew(Summary, STextBlock).Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
						+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0).VAlign(VAlign_Center)
						[SAssignNew(Chevron, STextBlock).Font(Style.LabelFont).Text(FText::FromString(TEXT("+")))]]]
				+ SVerticalBox::Slot().AutoHeight()
				[SAssignNew(DetailsBox, SBox).MaxDesiredHeight(220).Visibility(EVisibility::Collapsed)
					[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Details, SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
					[SAssignNew(GoalBox, SBox).MaxDesiredHeight(100)
						[SNew(SScrollBox) + SScrollBox::Slot()
							[SAssignNew(GoalText, STextBlock).Font(Style.LabelFont).AutoWrapText(true)]]]
					+ SVerticalBox::Slot().AutoHeight().Padding(8, 2)
					[SAssignNew(FeedbackBox, SBox).MaxDesiredHeight(64)
						[SNew(SScrollBox) + SScrollBox::Slot()
							[SAssignNew(Feedback, STextBlock).Font(Style.LabelFont).AutoWrapText(true)]]]
					+ SVerticalBox::Slot().AutoHeight().Padding(4, 2)
					[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
						[SAssignNew(Pause, SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 4))
							.Tag("NativeChat.PlanGoal.Pause").ToolTipText(LOCTEXT("AskTheAgentToPauseThisGoalf360d5", "Ask the agent to pause this goal"))
							.OnClicked_Lambda([this] { return Control(TEXT("pause")); })
							[SNew(STextBlock).Font(Style.LabelFont).Text(LOCTEXT("PauseGoal15d638", "Pause goal"))]]
						+ SHorizontalBox::Slot().AutoWidth()
						[SAssignNew(Clear, SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 4))
							.Tag("NativeChat.PlanGoal.Clear").ToolTipText(LOCTEXT("AskTheAgentToClearThisGoalChatMessagesAreKept5aaa5b", "Ask the agent to clear this goal; chat messages are kept"))
							.OnClicked_Lambda([this] { return Control(TEXT("clear")); })
							[SNew(STextBlock).Font(Style.LabelFont).Text(LOCTEXT("ClearGoale9633e", "Clear goal"))]]]
					+ SVerticalBox::Slot().AutoHeight().Padding(8, 2)
					[SAssignNew(Truncation, STextBlock).Font(Style.LabelFont).AutoWrapText(true)
						.Text(LOCTEXT("PlanDetailsAreShortenedProgressRefersToTheStepsShownb72910", "Plan details are shortened. Progress refers to the steps shown."))]
					+ SVerticalBox::Slot().AutoHeight()
					[SAssignNew(PlanBox, SBox).HeightOverride(0)
						[SAssignNew(PlanList, SListView<TSharedPtr<FACPPlanEntry>>)
							.ListItemsSource(&Entries).SelectionMode(ESelectionMode::None)
							.ListViewStyle(&Style.TranscriptList).ConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible)
							.OnGenerateRow(this, &SNativePlanGoal::GenerateRow)]]]]]]];
		FRuntimeHostSessionBridge::Get().OnPlanGoalChanged.AddSP(this, &SNativePlanGoal::OnChanged);
		FACPAgentManager::Get().OnAgentStateChanged.AddSP(this, &SNativePlanGoal::OnState);
		FACPSessionManager::Get().OnSessionClosed.AddSP(this, &SNativePlanGoal::OnClosed);
	}
	~SNativePlanGoal() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true;
		FRuntimeHostSessionBridge::Get().OnPlanGoalChanged.RemoveAll(this);
		FACPAgentManager::Get().OnAgentStateChanged.RemoveAll(this);
		FACPSessionManager::Get().OnSessionClosed.RemoveAll(this);
		Wake.Stop();
	}
	void SetSession(const FString& Id)
	{
		if (bStopped || SessionId == Id) return;
		SessionId = Id; SetExpanded(false); ReadCache();
	}
	bool Apply(const FString& Id, const FNativePlanGoalState& State, const FString& Provider, bool bReady)
	{ return !bStopped && !SessionId.IsEmpty() && SessionId == Id && Update(FormatNativePlanGoal(State, Provider, bReady)); }
	const FNativePlanGoalView& GetView() const { return View; }
#if WITH_DEV_AUTOMATION_TESTS
	void ExpandForTest(bool Value) { SetExpanded(Value); }
#endif
private:
	void ReadCache()
	{
		auto& Bridge = FRuntimeHostSessionBridge::Get();
		if (const auto* State = Bridge.FindSessionPlanGoal(SessionId))
		{
			FString Agent, ProviderSession; Bridge.GetLiveSessionIdentity(SessionId, Agent, ProviderSession);
			const auto Ready = Bridge.GetSessionState(SessionId);
			Apply(SessionId, *State, Bridge.ProviderIdForAgent(Agent), Ready.IsSet()
				&& (*Ready == EACPClientState::Ready || *Ready == EACPClientState::InSession || *Ready == EACPClientState::Prompting));
		}
		else Update(FNativePlanGoalView());
	}
	bool Update(FNativePlanGoalView Next)
	{
		if (SameView(View, Next)) return false;
		const bool PlanChanged = !SameEntries(View.Entries, Next.Entries);
		View = MoveTemp(Next);
		Summary->SetText(View.Summary);
		GoalText->SetText(View.GoalDetail); Feedback->SetText(FText::FromString(View.Feedback));
		GoalBox->SetVisibility(View.GoalDetail.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		FeedbackBox->SetVisibility(View.Feedback.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Pause->SetVisibility(View.bCanPause ? EVisibility::Visible : EVisibility::Collapsed);
		Clear->SetVisibility(View.bCanClear ? EVisibility::Visible : EVisibility::Collapsed);
		Pause->SetEnabled(!View.bPending); Clear->SetEnabled(!View.bPending);
		Truncation->SetVisibility(View.bTruncated ? EVisibility::Visible : EVisibility::Collapsed);
		if (PlanChanged)
		{
			Entries.Reset();
			for (const auto& Entry : View.Entries) Entries.Add(MakeShared<FACPPlanEntry>(Entry));
			PlanList->RequestListRefresh();
			PlanBox->SetHeightOverride(FMath::Min(Entries.Num() * 44.0f, 160.0f));
			PlanBox->SetVisibility(Entries.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		}
		SetVisibility(View.bVisible ? EVisibility::Visible : EVisibility::Collapsed);
		Wake.Request(); return true;
	}
	void SetExpanded(bool Value)
	{
		bExpanded = Value;
		DetailsBox->SetVisibility(Value ? EVisibility::Visible : EVisibility::Collapsed);
		Chevron->SetText(FText::FromString(Value ? TEXT("−") : TEXT("+")));
		Wake.Request();
	}
	void OnChanged(const FString& Id) { if (!bStopped && Id == SessionId) ReadCache(); }
	void OnState(const FString& Id, const FString&, EACPClientState, const FString&) { OnChanged(Id); }
	void OnClosed(const FString& Id) { if (Id == SessionId) SetSession(FString()); }
	FReply Control(const TCHAR* Action)
	{
		if (bStopped || SessionId.IsEmpty()) return FReply::Handled();
		FString Error;
		if (!FRuntimeHostSessionBridge::Get().SendGoalControl(SessionId, Action, &Error))
		{
			ReadCache();
			FNativePlanGoalView Next = View; Next.Feedback = Error.Left(1200); Next.bVisible = true;
			Update(MoveTemp(Next));
		}
		return FReply::Handled();
	}
	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FACPPlanEntry> Entry, const TSharedRef<STableViewBase>& Owner)
	{
		const FText Status = Entry->Status == EACPPlanEntryStatus::Completed ? LOCTEXT("PlanEntrye9b450d14b", "Done")
			: Entry->Status == EACPPlanEntryStatus::InProgress ? LOCTEXT("PlanEntryb6bd42e4e7", "In progress") : LOCTEXT("PlanEntry96f608c16c", "Pending");
		const FText Detail = Entry->Priority == EACPPlanEntryPriority::High ? FText::Format(LOCTEXT("HighPriorityStep", "{Status} · High priority"), FFormatNamedArguments{{TEXT("Status"), Status}}) : Status;
		return SNew(STableRow<TSharedPtr<FACPPlanEntry>>, Owner).Style(&FNativeChatStyle::Get().TranscriptRow).Padding(FMargin(8, 4))
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(Detail)]
				+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont)
					.Text(FText::FromString(Entry->Content)).AutoWrapText(true)]];
	}
	FString SessionId;
	bool bStopped = false, bExpanded = false;
	FNativePlanGoalView View;
	TArray<TSharedPtr<FACPPlanEntry>> Entries;
	TSharedPtr<STextBlock> Summary, Chevron, GoalText, Feedback, Truncation;
	TSharedPtr<SVerticalBox> Details;
	TSharedPtr<SBox> DetailsBox, GoalBox, FeedbackBox, PlanBox;
	TSharedPtr<SButton> Pause, Clear;
	TSharedPtr<SListView<TSharedPtr<FACPPlanEntry>>> PlanList;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativePlanGoal() { return SNew(SNativePlanGoal); }
void SetNativePlanGoalSession(const TSharedRef<SWidget>& Widget, const FString& Id)
{ StaticCastSharedRef<SNativePlanGoal>(Widget)->SetSession(Id); }
void ShutdownNativePlanGoal(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativePlanGoal>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
FNativePlanGoalView NativePlanGoalViewForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativePlanGoal>(Widget)->GetView(); }
bool ApplyNativePlanGoalForTest(const TSharedRef<SWidget>& Widget, const FString& Id, const FNativePlanGoalState& State, const FString& Provider, bool bReady)
{ return StaticCastSharedRef<SNativePlanGoal>(Widget)->Apply(Id, State, Provider, bReady); }
void ExpandNativePlanGoalForTest(const TSharedRef<SWidget>& Widget, bool bExpanded)
{ StaticCastSharedRef<SNativePlanGoal>(Widget)->ExpandForTest(bExpanded); }
#endif
}

#undef LOCTEXT_NAMESPACE
