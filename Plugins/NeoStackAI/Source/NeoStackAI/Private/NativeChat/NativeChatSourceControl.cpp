// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSourceControl.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlWindowsModule.h"
#include "SourceControlWindows.h"
#include "Modules/ModuleManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Styling/AppStyle.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#define LOCTEXT_NAMESPACE "NeoStack.NativeChatSourceControl"

namespace NeoStackNativeChat
{
namespace
{
ISourceControlModule* Module()
{
	return FModuleManager::GetModulePtr<ISourceControlModule>(TEXT("SourceControl"));
}
class FEditorSourceControlBackend final : public INativeSourceControlBackend,
										  public TSharedFromThis<FEditorSourceControlBackend>
{
	FDelegateHandle ProviderHandle, StateHandle;
	ISourceControlProvider* Provider = nullptr;
	// Stock Git/Perforce emit from Tick on the editor thread. A third-party
	// off-thread notification must not enter Slate; opening the menu refreshes
	// its cached status explicitly instead. No queued module code survives unload.
	void StateChanged()
	{
		if (IsInGameThread())
		{
			Changed.Broadcast();
		}
	}
	void Bind(ISourceControlProvider& Next)
	{
		Provider = &Next;
		StateHandle = Provider->RegisterSourceControlStateChanged_Handle(
			FSourceControlStateChanged::FDelegate::CreateSP(this, &FEditorSourceControlBackend::StateChanged));
	}
	void Replaced(ISourceControlProvider& Old, ISourceControlProvider& Next)
	{
		if (!IsInGameThread())
		{
			return;
		}
		Old.UnregisterSourceControlStateChanged_Handle(StateHandle);
		StateHandle.Reset();
		Bind(Next);
		Changed.Broadcast();
	}

public:
	void Start()
	{
		if (auto* SC = Module())
		{
			Bind(SC->GetProvider());
			ProviderHandle = SC->RegisterProviderChanged(
				FSourceControlProviderChanged::FDelegate::CreateSP(this, &FEditorSourceControlBackend::Replaced));
		}
	}
	~FEditorSourceControlBackend() override
	{
		Stop();
	}
	void Stop() override
	{
		if (auto* SC = Module())
		{
			if (Provider && &SC->GetProvider() == Provider && StateHandle.IsValid())
			{
				Provider->UnregisterSourceControlStateChanged_Handle(StateHandle);
			}
			if (ProviderHandle.IsValid())
			{
				SC->UnregisterProviderChanged(ProviderHandle);
			}
		}
		Provider = nullptr;
		StateHandle.Reset();
		ProviderHandle.Reset();
		Changed.Clear();
	}
	FNativeSourceControlSnapshot Read() override
	{
		return ReadNativeSourceControlSnapshot();
	}
	bool Changelists(FText& Error) override
	{
		return OpenNativeSourceControlChangelists(Error);
	}
	bool Review(FText& Error) override
	{
		return OpenNativeSourceControlReview(Error);
	}
};
} // namespace
FNativeSourceControlSnapshot ReadNativeSourceControlSnapshot()
{
	FNativeSourceControlSnapshot State;
	auto* SC = Module();
	if (!SC || !SC->IsEnabled())
	{
		return State;
	}
	auto& Provider = SC->GetProvider();
	State.bEnabled = true;
	State.Provider = Provider.GetName().ToString();
	State.bConnected = Provider.IsAvailable();
	const auto Status = Provider.GetStatus();
	if (const auto* Branch = Status.Find(ISourceControlProvider::EStatus::Branch))
	{
		State.Branch = *Branch;
	}
#if ENGINE_MINOR_VERSION >= 8
	State.HasChanges = Provider.HasChangesToCheckIn();
#else
	const auto Count = Provider.GetNumLocalChanges();
	if (Count.IsSet() && Count.GetValue() >= 0)
	{
		State.ChangesCount = Count.GetValue();
		State.HasChanges = Count.GetValue() > 0;
	}
#endif
	return State;
}
FText DescribeNativeSourceControl(const FNativeSourceControlSnapshot& S)
{
	if (!S.bEnabled) return LOCTEXT("Disabled", "Source control is not enabled in this editor.");
	FFormatOrderedArguments Lines{FText::Format(LOCTEXT("ProviderStatus", "{Provider} · {Status}"), FFormatNamedArguments{{TEXT("Provider"), FText::FromString(S.Provider)}, {TEXT("Status"), S.bConnected ? LOCTEXT("Connected", "Connected") : LOCTEXT("Unavailable", "Unavailable")}})};
	if (!S.Branch.IsEmpty()) Lines.Add(FText::Format(LOCTEXT("Branch", "Branch: {Branch}"), FFormatNamedArguments{{TEXT("Branch"), FText::FromString(S.Branch)}}));
	if (!S.bConnected) Lines.Add(LOCTEXT("CachedBranch", "Cached branch; change status unavailable."));
	else if (S.ChangesCount.IsSet()) Lines.Add(FText::Format(LOCTEXT("ChangeCount", "Reported local changes: {Count}"), FFormatNamedArguments{{TEXT("Count"), S.ChangesCount.GetValue()}}));
	else if (S.HasChanges.IsSet()) Lines.Add(S.HasChanges.GetValue() ? LOCTEXT("HasChanges", "Provider reports changes to check in.") : LOCTEXT("NoChanges", "Provider reports no changes to check in."));
	else Lines.Add(LOCTEXT("UnknownChanges", "Change status is not reported by this provider."));
	return FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines);
}
bool OpenNativeSourceControlChangelists(FText& Error)
{
	Error = FText();
	auto& SourceControlWindows = ISourceControlWindowsModule::Get();
	if (!SourceControlWindows.CanShowChangelistsTab())
	{
		Error = LOCTEXT("ThisProviderDoesNotSupportTheEditorChangelistWindow1a0ae7", "This provider does not support the editor changelist window.");
		return false;
	}
	SourceControlWindows.ShowChangelistsTab();
	return true;
}
bool OpenNativeSourceControlReview(FText& Error)
{
	Error = FText();
	if (!FSourceControlWindows::CanChoosePackagesToCheckIn())
	{
		Error = LOCTEXT("ReviewIsUnavailableWhileSourceControlIsDisconnectedBusyOdf63c8", "Review is unavailable while source control is disconnected, busy, or reports no changes.");
		return false;
	}
	if (!FSourceControlWindows::ChoosePackagesToCheckIn())
	{
		Error = LOCTEXT("TheEditorCouldNotOpenTheCheckInReview29cb1d", "The editor could not open the check-in review.");
		return false;
	}
	return true;
}
class SNativeSourceControlIndicator final : public SCompoundWidget
{
	TSharedPtr<INativeSourceControlBackend> Backend;
	FDelegateHandle ChangedHandle;
	TWeakPtr<FActiveTimerHandle> RefreshHandle;
	TWeakPtr<SNotificationItem> FailureNotice;
	bool bEditorFeedback = false;
	FNativeSourceControlSnapshot State;
	FText Detail, Outcome;
	FNativeSettingsWake Wake{*this};
	bool bStopped = false;
	void QueueRefresh()
	{
		if (!IsInGameThread() || bStopped || RefreshHandle.IsValid())
		{
			return;
		}
		RefreshHandle = RegisterActiveTimer(
			0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeSourceControlIndicator::FlushRefresh));
	}
	EActiveTimerReturnType FlushRefresh(double, float)
	{
		RefreshHandle.Reset();
		Refresh();
		return EActiveTimerReturnType::Stop;
	}
	void Refresh()
	{
		if (bStopped)
		{
			return;
		}
		State = Backend->Read();
		Detail = DescribeNativeSourceControl(State);
		Invalidate(EInvalidateWidgetReason::Layout);
		Wake.Request();
	}
	TSharedRef<SWidget> Menu()
	{
		Refresh();
		FMenuBuilder Builder(true, nullptr);
		Builder.AddWidget(
			SNew(SBox).WidthOverride(260)
			[
				SNew(STextBlock)
				.Text(Outcome.IsEmpty() ? Detail : FText::Join(FText::AsCultureInvariant(TEXT("\n\n")), FFormatOrderedArguments{Detail, Outcome}))
				.Font(FNativeChatStyle::Get().LabelFont)
				.WrapTextAt(260)
			], FText(), true);
		Builder.AddMenuEntry(LOCTEXT("ViewChangelistsffac7c", "View changelists"), FText(), FSlateIcon(),
							 FUIAction(FExecuteAction::CreateSPLambda(this, [this] { Action(false); })));
		Builder.AddMenuEntry(LOCTEXT("ReviewSubmitChanges31c1f7", "Review / submit changes…"),
							 LOCTEXT("ReviewWorkflow", "Opens Unreal's review workflow. Some providers may save dirty packages. You choose whether to submit."),
							 FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(this, [this] { Action(true); })));
		return Builder.MakeWidget();
	}

public:
	SLATE_BEGIN_ARGS(SNativeSourceControlIndicator)
	{
	}
	SLATE_ARGUMENT(TSharedPtr<INativeSourceControlBackend>, Backend)
	SLATE_ATTRIBUTE(bool, Compact)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args)
	{
		Backend = Args._Backend;
		bEditorFeedback = !Backend.IsValid();
		if (!Backend)
		{
			auto Editor = MakeShared<FEditorSourceControlBackend>();
			Editor->Start();
			Backend = Editor;
		}
		ChangedHandle = Backend->Changed.AddSP(this, &SNativeSourceControlIndicator::QueueRefresh);
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot
		[
			SNew(SBox).MaxDesiredWidth(192)
			[
				SNew(SComboButton)
				.Tag("NativeChat.SourceControl")
				.ComboButtonStyle(&Style.ComboButton)
				.HasDownArrow(false)
				.ContentPadding(FMargin(4, 2))
				.ToolTipText_Lambda([this]
				{
					return Outcome.IsEmpty() ? Detail : FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{Detail, Outcome});
				})
				.AccessibleText_Lambda([this] { return Detail; })
				.OnGetMenuContent(this, &SNativeSourceControlIndicator::Menu)
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("MainFrame.ConnectToSourceControl"))
					]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(4, 0)
					[
						SNew(STextBlock).Font(Style.LabelFont)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Visibility_Lambda([Compact = Args._Compact]
						{
							return Compact.Get(false) ? EVisibility::Collapsed : EVisibility::Visible;
						})
						.Text_Lambda([this]
						{
							return (!State.bEnabled ? LOCTEXT("NoVcs7e0ec5", "No VCS") : (!State.Branch.IsEmpty() ? FText::FromString(State.Branch) : FText::FromString(State.Provider)));
						})
					]
				]
			]
		];
		Refresh();
	}
	~SNativeSourceControlIndicator() override
	{
		Shutdown();
	}
	void Shutdown()
	{
		if (bStopped)
		{
			return;
		}
		bStopped = true;
		Wake.Stop();
		if (auto Notice = FailureNotice.Pin())
		{
			Notice->ExpireAndFadeout();
		}
		FailureNotice.Reset();
		if (auto Timer = RefreshHandle.Pin())
		{
			UnRegisterActiveTimer(Timer.ToSharedRef());
		}
		RefreshHandle.Reset();
		if (Backend)
		{
			Backend->Changed.Remove(ChangedHandle);
			Backend->Stop();
			Backend.Reset();
		}
	}
	bool Action(bool Review)
	{
		if (bStopped)
		{
			return false;
		}
		// Editor windows may pump Slate/reenter shutdown. Keep the backend alive
		// across the explicit action, and never re-arm a stopped widget afterward.
		const auto ActionBackend = Backend;
		FText Error;
		const bool Accepted = Review ? ActionBackend->Review(Error) : ActionBackend->Changelists(Error);
		if (bStopped)
		{
			return Accepted;
		}
		Outcome =
			Accepted
				? (Review ? LOCTEXT("ReviewRequested", "Editor review requested. Submission and cancellation are handled in that window.")
						  : LOCTEXT("ChangelistsRequested", "Changelist window requested."))
				: Error;
		if (!Accepted && bEditorFeedback)
		{
			if (auto Previous = FailureNotice.Pin())
			{
				Previous->ExpireAndFadeout();
			}
			FNotificationInfo Info(Outcome);
			Info.ExpireDuration = 5.0f;
			Info.FadeOutDuration = 0.25f;
			Info.bFireAndForget = true;
			// Core Slate notification content only: no delegate or module-owned widget
			// is retained by the global notification manager.
			FailureNotice = FSlateNotificationManager::Get().AddNotification(Info);
			if (auto Notice = FailureNotice.Pin())
			{
				Notice->SetCompletionState(SNotificationItem::CS_Fail);
			}
		}
		Wake.Request();
		return Accepted;
	}
	bool HasWake() const
	{
		return Wake.IsPending() || RefreshHandle.IsValid();
	}
	FString GetDetail() const
	{
		return FText::Join(FText::AsCultureInvariant(TEXT("\n")), FFormatOrderedArguments{Detail, Outcome}).ToString();
	}
};
TSharedRef<SWidget> BuildNativeSourceControlIndicator(TAttribute<bool> Compact,
													  TSharedPtr<INativeSourceControlBackend> Backend)
{
	return SNew(SNativeSourceControlIndicator).Backend(Backend).Compact(Compact);
}
void ShutdownNativeSourceControlIndicator(const TSharedRef<SWidget>& Widget)
{
	StaticCastSharedRef<SNativeSourceControlIndicator>(Widget)->Shutdown();
}
#if WITH_DEV_AUTOMATION_TESTS
bool NativeSourceControlWakeForTest(const TSharedRef<SWidget>& Widget)
{
	return StaticCastSharedRef<SNativeSourceControlIndicator>(Widget)->HasWake();
}
FString NativeSourceControlDetailForTest(const TSharedRef<SWidget>& Widget)
{
	return StaticCastSharedRef<SNativeSourceControlIndicator>(Widget)->GetDetail();
}
bool NativeSourceControlActionForTest(const TSharedRef<SWidget>& Widget, bool Review)
{
	return StaticCastSharedRef<SNativeSourceControlIndicator>(Widget)->Action(Review);
}
#endif
} // namespace NeoStackNativeChat

#undef LOCTEXT_NAMESPACE
