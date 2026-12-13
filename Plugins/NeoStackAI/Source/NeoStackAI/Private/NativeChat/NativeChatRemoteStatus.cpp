// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatRemoteStatus.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatRemoteStatus"

namespace NeoStackNativeChat
{
namespace
{
FString DisplayText(const FString& Text, int32 Limit)
{
	FString Out = Text.Left(Limit);
	if (!Out.IsEmpty() && Out[Out.Len() - 1] >= 0xd800 && Out[Out.Len() - 1] <= 0xdbff) Out.LeftChopInline(1);
	for (TCHAR& C : Out) if (C < 32 && C != TEXT('\n') && C != TEXT('\t')) C = TEXT(' ');
	return Out;
}
class FMirrorStatusSource final : public INativeRemoteStatusSource
{
public:
	bool Read(const FString& Id, FNeoStackRemoteSessionStatus& Out) const override
	{ return FNeoStackSessionMirror::Get().GetRemoteSessionStatus(Id, Out); }
	FNeoStackSessionMirror::FOnRemoteStatusChanged& Changed() override
	{ return FNeoStackSessionMirror::Get().OnRemoteStatusChanged; }
};
}

FNativeRemoteStatusView FormatNativeRemoteStatus(const FNeoStackRemoteSessionStatus& Status)
{
	FNativeRemoteStatusView View;
	if (Status.LocalId.IsEmpty() || Status.LocalId.Len() > 256) return View;
	View.bVisible = true;
	const bool Released = Status.Mirror == TEXT("released"), Stalled = Status.Mirror == TEXT("stalled");
	const bool Known = Released || Stalled || Status.Mirror == TEXT("ok");
	View.bAttention = !Released && (Stalled || !Status.LastError.IsEmpty());
	View.bCanStop = Known && !Released && Status.bRemoteControlled && !Status.ChatId.IsEmpty() && Status.ChatId.Len() <= 256 && !Status.bChatIdTruncated;
	View.Label = Released ? LOCTEXT("Remote7a8c624fb3", "Remote mirroring stopped") : Stalled ? LOCTEXT("Remote0fbbe3a5a9", "Remote mirror stalled")
		: !Status.LastError.IsEmpty() ? LOCTEXT("Remote66e943a509", "Remote mirror issue") : Status.bRemoteControlled && Known ? LOCTEXT("Remote12406980a1", "Remote control") : LOCTEXT("Remote726fec8ad6", "Remote status");
	FText Origin;
	if (Status.Origin == TEXT("mobile")) Origin = LOCTEXT("Remoteb1d7024593", "Mobile");
	else if (Status.Origin == TEXT("web")) Origin = LOCTEXT("Remotea8323a2a9b", "Web");
	else if (Status.Origin == TEXT("desktop")) Origin = LOCTEXT("Remote532c67fe1b", "Desktop");
	if (!Origin.IsEmpty()) View.Label = FText::Format(LOCTEXT("OriginStatus", "{Origin} · {Status}"), FFormatNamedArguments{{TEXT("Origin"), Origin}, {TEXT("Status"), View.Label}});
	FFormatOrderedArguments Details;
	Details.Add(LOCTEXT("RemoteDetailsTitle", "Remote status for this chat\n\n"));
	if (!Status.Origin.IsEmpty()) Details.Add(FText::Format(LOCTEXT("RecordedOrigin", "Recorded remote origin: {Origin}.\n"), FFormatNamedArguments{{TEXT("Origin"), FText::FromString(DisplayText(Status.Origin, 64))}}));
	Details.Add(Released ? LOCTEXT("Remotefe379aa7e5", "Mirroring: stopped for this local copy.\nRemote control: stopped.\n")
		: Stalled ? LOCTEXT("Remoted2d63924a1", "Mirroring: uploads stalled.\n") : Known ? LOCTEXT("Remote7f67c7561f", "Mirroring: no stalled upload is recorded.\n")
		: LOCTEXT("Remote607f68c50c", "Mirroring: state unavailable.\n"));
	if (!Released && Known) Details.Add(Status.bRemoteControlled
		? LOCTEXT("Remotec93fa06638", "Remote control: enabled for this chat.\n") : LOCTEXT("Remotee19b334bfb", "Remote control: not enabled for this chat.\n"));
	if (!Status.LastError.IsEmpty())
	{
		Details.Add(FText::Format(LOCTEXT("RecordedReason", "\nRecorded reason: {Reason}"), FFormatNamedArguments{{TEXT("Reason"), FText::FromString(DisplayText(Status.LastError, 2048))}}));
		if (Status.bErrorTruncated || Status.LastError.Len() > 2048) Details.Add(LOCTEXT("Remote5ded073f36", "\n[Reason shortened to 2,048 characters.]"));
		Details.Add(FText::AsCultureInvariant(TEXT("\n")));
	}
	if (Stalled) Details.Add(LOCTEXT("Remote9ea0a2d353", "\nRemote viewers may be missing recent messages. Your local conversation remains available; Export chat can preserve a copy.\n"));
	else if (Released) Details.Add(LOCTEXT("Remote8f7d60a943", "\nYour local conversation remains available. Review the recorded reason before starting another remote chat.\n"));
	Details.Add(LOCTEXT("Remote2926a444ef", "\nThese are the mirror's recorded facts. Account shows the device connection separately.\n"));
	if (!Status.ChatId.IsEmpty()) Details.Add(FText::Format(Status.bChatIdTruncated ? LOCTEXT("ShortRemoteId", "\nRemote chat: {Id} [shortened]") : LOCTEXT("RemoteId", "\nRemote chat: {Id}"), FFormatNamedArguments{{TEXT("Id"), FText::FromString(DisplayText(Status.ChatId, 256))}}));
	View.Detail = FText::Join(FText(), Details);
	return View;
}

class SNativeRemoteStatus final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeRemoteStatus) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<INativeRemoteStatusSource> InSource, FNativeRemoteStopRequested InStop)
	{
		Source = InSource; OnStop = MoveTemp(InStop); SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SAssignNew(Combo, SComboButton).Tag("NativeChat.RemoteStatus")
			.ComboButtonStyle(&Style.ComboButton).HasDownArrow(true).ContentPadding(FMargin(6, 2))
			.ToolTipText(LOCTEXT("ViewThisChatSRecordedRemoteOriginMirroringAndControlStatusd48334", "View this chat's recorded remote origin, mirroring and control status"))
			.OnGetMenuContent(this, &SNativeRemoteStatus::BuildDetails)
			.ButtonContent()[SAssignNew(Label, STextBlock).Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		Source->Changed().AddSP(this, &SNativeRemoteStatus::Refresh);
	}
	~SNativeRemoteStatus() override { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; ++Generation;
		Source->Changed().RemoveAll(this); OnStop.Unbind(); Combo->SetIsOpen(false);
		SessionId.Reset(); Snapshot = {}; View = {}; RetireDetails(); Label->SetText(FText::GetEmpty()); SetVisibility(EVisibility::Collapsed); Wake.Stop(); Source.Reset();
	}
	void SetSession(const FString& Id)
	{
		if (bStopped || SessionId == Id) return;
		++Generation; SessionId = Id; RetireDetails(); Combo->SetIsOpen(false);
		Refresh();
	}
	const FNativeRemoteStatusView& GetView() const { return View; }
	TSharedRef<SWidget> BuildDetails()
	{
		if (bStopped || !View.bVisible || SessionId.IsEmpty()) return SNullWidget::NullWidget;
		const FString Id = SessionId;
		const uint64 OwnerGeneration = Generation;
		const FString ChatId = Snapshot.ChatId;
		TSharedPtr<STextBlock> Details;
		TSharedPtr<SButton> Stop;
		const auto& Style = FNativeChatStyle::Get();
		auto Content = SNew(SBox).WidthOverride(280).MaxDesiredHeight(320)
		[SNew(SBorder).BorderImage(&Style.Panel).Padding(10)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1)
		[SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Details, STextBlock).Tag("NativeChat.RemoteStatus.Details")
			.Text(View.Detail).Font(Style.LabelFont).AutoWrapText(true)]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)
		[SAssignNew(Stop, SButton).Tag("NativeChat.RemoteStatus.Stop").ButtonStyle(&Style.QuietButton)
			.Visibility(View.bCanStop && OnStop.IsBound() ? EVisibility::Visible : EVisibility::Collapsed)
			.Text(LOCTEXT("StopRemoteControl183c53", "Stop remote control…"))
			.OnClicked_Lambda([Weak = TWeakPtr<SNativeRemoteStatus>(SharedThis(this)), Id, OwnerGeneration, ChatId]
			{
				if (auto Self = Weak.Pin()) Self->RequestStop(Id, OwnerGeneration, ChatId);
				return FReply::Handled();
			})]]];
		DetailText = Details; DetailStop = Stop;
		return Content;
	}
private:
	void RetireDetails()
	{
		if (auto Stop = DetailStop.Pin()) Stop->SetVisibility(EVisibility::Collapsed);
		DetailStop.Reset(); DetailText.Reset();
	}
	void Refresh()
	{
		if (bStopped) return;
		FNeoStackRemoteSessionStatus Current;
		const bool Found = !SessionId.IsEmpty() && Source->Read(SessionId, Current) && Current.LocalId == SessionId;
		if (!Found) Current = {};
		const bool BindingChanged = Snapshot.ChatId != Current.ChatId;
		Snapshot = MoveTemp(Current);
		FNativeRemoteStatusView Next = FormatNativeRemoteStatus(Snapshot);
		if (View == Next) return;
		View = MoveTemp(Next);
		Label->SetText(View.Label);
		Label->SetColorAndOpacity(View.bAttention ? FStyleColors::Warning : FSlateColor::UseSubduedForeground());
		SetVisibility(View.bVisible ? EVisibility::Visible : EVisibility::Collapsed);
		if (auto Detail = DetailText.Pin()) Detail->SetText(View.Detail);
		// Visibility is a cached Slate attribute: update it with the event so a
		// released action retires immediately, without waiting for a prepass.
		if (auto Stop = DetailStop.Pin()) Stop->SetVisibility(View.bCanStop && OnStop.IsBound() ? EVisibility::Visible : EVisibility::Collapsed);
		// Same-chat status changes update the retained detail and cached action
		// visibility in place, preserving the reader's scroll position. A new
		// remote binding or disappeared record retires the old menu entirely.
		if (BindingChanged || !View.bVisible) { RetireDetails(); Combo->SetIsOpen(false); }
		Wake.Request();
	}
	void RequestStop(const FString& Id, uint64 OwnerGeneration, const FString& ChatId)
	{
		if (bStopped || Generation != OwnerGeneration || SessionId != Id || !OnStop.IsBound()) return;
		FNeoStackRemoteSessionStatus Current;
		if (!Source->Read(Id, Current) || Current.LocalId != Id || Current.ChatId != ChatId || !FormatNativeRemoteStatus(Current).bCanStop) return;
		const auto KeepAlive = SharedThis(this); const auto Callback = OnStop;
		Combo->SetIsOpen(false); Callback.Execute(Id);
	}
	TSharedPtr<INativeRemoteStatusSource> Source;
	FNativeRemoteStopRequested OnStop;
	FString SessionId;
	uint64 Generation = 0;
	bool bStopped = false;
	FNeoStackRemoteSessionStatus Snapshot;
	FNativeRemoteStatusView View;
	TSharedPtr<SComboButton> Combo;
	TSharedPtr<STextBlock> Label;
	TWeakPtr<STextBlock> DetailText;
	TWeakPtr<SButton> DetailStop;
	FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeRemoteStatus(FNativeRemoteStopRequested OnStop)
{ return SNew(SNativeRemoteStatus, MakeShared<FMirrorStatusSource>(), MoveTemp(OnStop)); }
void SetNativeRemoteStatusSession(const TSharedRef<SWidget>& Widget, const FString& Id)
{ StaticCastSharedRef<SNativeRemoteStatus>(Widget)->SetSession(Id); }
void ShutdownNativeRemoteStatus(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeRemoteStatus>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeRemoteStatusForTest(const TSharedRef<INativeRemoteStatusSource>& Source, FNativeRemoteStopRequested OnStop)
{ return SNew(SNativeRemoteStatus, Source, MoveTemp(OnStop)); }
FNativeRemoteStatusView NativeRemoteStatusViewForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeRemoteStatus>(Widget)->GetView(); }
TSharedRef<SWidget> NativeRemoteStatusDetailsForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeRemoteStatus>(Widget)->BuildDetails(); }
#endif
}

#undef LOCTEXT_NAMESPACE
