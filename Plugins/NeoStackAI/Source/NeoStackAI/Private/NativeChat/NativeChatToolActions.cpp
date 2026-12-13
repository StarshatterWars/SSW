// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatToolActions.h"
#include "NativeChat/NativeChatDesign.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPSessionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatToolActions"

namespace NeoStackNativeChat
{
namespace
{
class FToolTerminalSource final : public INativeToolTerminalSource, public TSharedFromThis<FToolTerminalSource>
{
public:
	void Bind()
	{
		RuntimeEvent = FRuntimeHostSessionBridge::Get().OnToolTerminalChanged.AddSP(this, &FToolTerminalSource::Notify);
		ClosedEvent = FACPSessionManager::Get().OnSessionClosed.AddSP(this, &FToolTerminalSource::Notify);
	}
	~FToolTerminalSource() override
	{
		FRuntimeHostSessionBridge::Get().OnToolTerminalChanged.Remove(RuntimeEvent);
		FACPSessionManager::Get().OnSessionClosed.Remove(ClosedEvent);
	}
	bool Read(const FString& Session, const FGuid& Message, const FString& Tool, FRuntimeToolTerminalSnapshot& Out) const override
	{ return FRuntimeHostSessionBridge::Get().GetToolTerminal(Session, Message, Tool, Out); }
	bool Stop(const FRuntimeToolTerminalSnapshot& Expected) override
	{ return FRuntimeHostSessionBridge::Get().StopToolTerminal(Expected); }
	FRuntimeHostSessionBridge::FOnToolTerminalChanged& Changed() override { return Events; }
private:
	void Notify(const FString& Session) { Events.Broadcast(Session); }
	FDelegateHandle RuntimeEvent, ClosedEvent;
	FRuntimeHostSessionBridge::FOnToolTerminalChanged Events;
};

class SNativeToolActions final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeToolActions) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<INativeToolTerminalSource> InSource, FString InSession, FGuid InMessage, FString InTool, TFunction<bool()> InCurrent)
	{
		Source = InSource; Session = MoveTemp(InSession); Message = InMessage; Tool = MoveTemp(InTool); IsCurrent = MoveTemp(InCurrent);
		const auto& Design = FNativeChatDesign::Get();
		FNativeDesignAction Action; Action.Label = LOCTEXT("Stop9e2534", "Stop"); Action.Tag = TEXT("NativeChat.ToolTerminal.Stop");
		Action.Emphasis = ENativeDesignEmphasis::Secondary; Action.OnClicked = FOnClicked::CreateSP(this, &SNativeToolActions::Stop);
		Button = MakeNativeDesignAction(MoveTemp(Action), SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,6,0)
				[SNew(SBox).WidthOverride(Design.IconSize).HeightOverride(Design.IconSize)
					[SNew(SImage).Image(NativeDesignIconBrush(ENativeDesignIcon::Terminal)).ColorAndOpacity(FSlateColor::UseForeground())]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SAssignNew(Label, STextBlock).Tag("NativeChat.ToolTerminal.StopLabel").OverflowPolicy(ETextOverflowPolicy::Ellipsis).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground())]);
		ChildSlot[Button.ToSharedRef()];
		Source->Changed().AddSP(this, &SNativeToolActions::Changed); Refresh();
	}
	~SNativeToolActions() override { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; Source->Changed().RemoveAll(this); IsCurrent = nullptr;
		Button->SetEnabled(false); SetVisibility(EVisibility::Collapsed); Snapshot = {}; Wake.Stop(); Source.Reset();
	}
private:
	void Changed(const FString& Id) { if (Id.IsEmpty() || Id.Equals(Session, ESearchCase::CaseSensitive)) Refresh(); }
	void Refresh()
	{
		if (bStopped) return;
		if (!IsCurrent || !IsCurrent()) { Shutdown(); return; }
		FRuntimeToolTerminalSnapshot Current;
		const bool Found = Source->Read(Session, Message, Tool, Current) && Current.SessionId.Equals(Session, ESearchCase::CaseSensitive) && Current.MessageId == Message && Current.ToolCallId.Equals(Tool, ESearchCase::CaseSensitive);
		if (Found && BoundOwner.Receipt.IsValid() && !Current.SameOwner(BoundOwner)) { Shutdown(); return; }
		if (Found && !BoundOwner.Receipt.IsValid()) BoundOwner = Current;
		const bool Visible = Found && Current.bKnownTerminal && Current.State != ERuntimeToolTerminalState::Exited && Current.State != ERuntimeToolTerminalState::Completed;
		const bool Enabled = Visible && Current.State == ERuntimeToolTerminalState::Running;
		const FString Text = Current.State == ERuntimeToolTerminalState::StopRequested ? TEXT("Stop requested") : TEXT("Stop");
		const FString Tip = Current.State == ERuntimeToolTerminalState::StopRequested
			? TEXT("The stop request was queued. Waiting for the runtime to report terminal exit; this is not an exit confirmation.")
			: Enabled ? TEXT("Stop this tool's running terminal in this chat")
			: TEXT("Stop is unavailable: this live tool has no unambiguous runtime-owned terminal receipt.");
		const bool ChangedView = Snapshot.State != Current.State || Snapshot.bKnownTerminal != Current.bKnownTerminal || !Snapshot.SameOwner(Current)
			|| GetVisibility().IsVisible() != Visible || Button->IsEnabled() != Enabled;
		Snapshot = MoveTemp(Current);
		// Explicit event-time attributes: stale buttons disable immediately, with
		// no paint-time cache reads or prepass-dependent action retirement.
		SetVisibility(Visible ? EVisibility::Visible : EVisibility::Collapsed); Button->SetEnabled(Enabled);
		Label->SetText(FText::FromString(Text)); Button->SetToolTipText(FText::FromString(Tip));
		if (ChangedView) Wake.Request();
	}
	FReply Stop()
	{
		if (bStopped || !IsCurrent || !IsCurrent()) { Shutdown(); return FReply::Handled(); }
		const auto KeepAlive = SharedThis(this); const auto OwnedSource = Source;
		FRuntimeToolTerminalSnapshot Current;
		if (!OwnedSource->Read(Session, Message, Tool, Current) || !Current.SameOwner(Snapshot) || Current.State != ERuntimeToolTerminalState::Running)
		{ Refresh(); return FReply::Handled(); }
		const bool Sent = OwnedSource->Stop(Current);
		if (!bStopped)
		{
			Refresh();
			if (!Sent && !bStopped) Button->SetToolTipText(LOCTEXT("TheRuntimeCouldNotAcceptThisStopRequestCheckThisChatSConnectionTe49e22", "The runtime could not accept this stop request. Check this chat's connection, then try again."));
		}
		return FReply::Handled();
	}
	TSharedPtr<INativeToolTerminalSource> Source;
	TSharedPtr<SButton> Button;
	TSharedPtr<STextBlock> Label;
	FString Session, Tool;
	FGuid Message;
	TFunction<bool()> IsCurrent;
	FRuntimeToolTerminalSnapshot Snapshot, BoundOwner;
	bool bStopped = false;
	FNativeSettingsWake Wake{*this};
};
}

TSharedRef<SWidget> BuildNativeToolActions(const FString& Session, const FGuid& Message, const FString& Tool, TFunction<bool()> IsCurrent)
{
	auto Source = MakeShared<FToolTerminalSource>(); Source->Bind();
	return SNew(SNativeToolActions, Source, Session, Message, Tool, MoveTemp(IsCurrent));
}
void ShutdownNativeToolActions(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeToolActions>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeToolActionsForTest(const TSharedRef<INativeToolTerminalSource>& Source,
	const FString& Session, const FGuid& Message, const FString& Tool, TFunction<bool()> IsCurrent)
{ return SNew(SNativeToolActions, Source, Session, Message, Tool, MoveTemp(IsCurrent)); }
#endif
}

#undef LOCTEXT_NAMESPACE
