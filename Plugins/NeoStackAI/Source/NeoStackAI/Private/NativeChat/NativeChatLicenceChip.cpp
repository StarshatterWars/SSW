// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatLicenceChip.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NeoStackAIModule.h"
#include "Styling/StyleColors.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeLicenceChip"

namespace NeoStackNativeChat
{
namespace
{
class FLiveLicenceSource final : public INativeLicenceSource
{
public:
	FLiveLicenceSource()
	{
		AuthHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda([this] { Bridge.Broadcast(); });
		AccountHandle = FEntitlementClient::Get().OnAccountChanged().AddLambda([this] { Bridge.Broadcast(); });
	}
	~FLiveLicenceSource() override
	{
		if (AuthHandle.IsValid()) FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(AuthHandle);
		if (AccountHandle.IsValid()) FEntitlementClient::Get().OnAccountChanged().Remove(AccountHandle);
	}
	FNativeLicenceSnapshot Read() const override
	{
		const auto& State = FNeoStackAIModule::GetAuthManager().GetState();
		const FEntitlementVerdict Verdict = FEntitlementClient::Get().GetVerdict();
		FNativeLicenceSnapshot Snapshot;
		Snapshot.Status = State.Status; Snapshot.bUnreachable = State.bUnreachable || Verdict.bUnreachable;
		Snapshot.bPending = Verdict.bPending; Snapshot.bEntitled = Verdict.bEntitled;
		Snapshot.Source = Verdict.Source; Snapshot.Refusal = Verdict.Refusal;
		Snapshot.LeaseExpiresAt = Verdict.LeaseExpiresAt; Snapshot.GraceEndsAt = Verdict.GraceEndsAt;
		Snapshot.NowSeconds = FDateTime::UtcNow().ToUnixTimestamp();
		return Snapshot;
	}
	FSimpleMulticastDelegate& Changed() override { return Bridge; }
private:
	FSimpleMulticastDelegate Bridge;
	FDelegateHandle AuthHandle, AccountHandle;
};
int32 DaysLeft(int64 EndsAt, int64 Now)
{
	return FMath::Max(1, int32(FMath::CeilToDouble(double(EndsAt - Now) / 86400.0)));
}
}

FNativeLicenceChipView FormatNativeLicenceChip(const FNativeLicenceSnapshot& S)
{
	FNativeLicenceChipView View;
	// Rows 0 and 4: verified, nothing to show.
	if (S.bEntitled && (S.Source == ELicenceSource::SourceBuild || S.Source == ELicenceSource::Live)) return View;
	View.bVisible = true;
	const bool bOffline = S.bUnreachable || S.Refusal == EEntitlementRefusal::OfflineNoLease || S.Refusal == EEntitlementRefusal::OfflineLeaseExpired;
	// A lease or grace while the gateway is merely being asked (startup
	// resume, refresh) is "Checking"/"Signing in", not "offline": only a
	// real outage earns the offline copy.
	if (S.bEntitled && S.Source == ELicenceSource::Lease && bOffline)
	{
		View.Label = LOCTEXT("ChipOfflineLease", "Working offline (lease)");
		View.Detail = FText::Format(LOCTEXT("DetailLease", "NeoStack cannot be reached; your saved licence keeps tools working until {Date}."),
			FFormatNamedArguments{{TEXT("Date"), FText::AsDate(FDateTime::FromUnixTimestamp(S.LeaseExpiresAt), EDateTimeStyle::Medium)}});
		return View;
	}
	if (S.bEntitled && S.Source == ELicenceSource::Grace && bOffline)
	{
		const int32 Days = DaysLeft(S.GraceEndsAt, S.NowSeconds);
		View.Label = FText::Format(LOCTEXT("ChipOfflineGrace", "Working offline (grace, {Days} days left)"), FFormatNamedArguments{{TEXT("Days"), Days}});
		View.Detail = FText::Format(LOCTEXT("DetailGrace", "NeoStack cannot be reached; tools keep working for {Days} more days while the plugin retries."), FFormatNamedArguments{{TEXT("Days"), Days}});
		return View;
	}
	if (S.Status == ENeoStackAuthStatus::SigningIn)
	{
		View.Label = LOCTEXT("ChipSigningIn", "Signing in");
		View.Detail = LOCTEXT("DetailSigningIn", "Finish signing in to NeoStack in your browser.");
		return View;
	}
	if (bOffline)
	{
		View.bAttention = true;
		View.Label = LOCTEXT("ChipOffline", "Offline");
		View.Detail = S.Refusal == EEntitlementRefusal::OfflineLeaseExpired
			? LOCTEXT("DetailLeaseExpired", "NeoStack cannot be reached and the saved licence has expired. Tools resume when the connection returns.")
			: LOCTEXT("DetailOfflineNoLease", "NeoStack cannot be reached. Tools resume when the connection returns.");
		return View;
	}
	if (S.bPending || S.Refusal == EEntitlementRefusal::VerificationPending
		|| (S.bEntitled && (S.Source == ELicenceSource::Lease || S.Source == ELicenceSource::Grace)))
	{
		View.Label = LOCTEXT("ChipChecking", "Checking");
		View.Detail = LOCTEXT("DetailChecking", "NeoStack is verifying access for this editor.");
		return View;
	}
	View.bAttention = true;
	switch (S.Refusal)
	{
	case EEntitlementRefusal::SignInRequired:
		View.Label = LOCTEXT("ChipSignedOut", "Signed out");
		View.Detail = LOCTEXT("DetailSignedOut", "Sign in to use NeoStack tools. The agent can start the sign-in for you.");
		break;
	case EEntitlementRefusal::OrgRequired:
		View.Label = LOCTEXT("ChipNotVerified", "Not verified");
		View.Detail = LOCTEXT("DetailOrgRequired", "Choose an organization in Account & usage.");
		break;
	default:
		View.Label = LOCTEXT("ChipNotVerified", "Not verified");
		View.Detail = LOCTEXT("DetailNotVerified", "Your account has no active NeoStack plan or Fab licence. Verify a Fab order in Account & usage.");
		break;
	}
	return View;
}

class SNativeLicenceChip final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeLicenceChip) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<INativeLicenceSource> InSource, FSimpleDelegate InOpen)
	{
		Source = InSource; OnOpen = MoveTemp(InOpen); SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SAssignNew(Button, SButton).Tag("NativeChat.LicenceChip").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(6, 2))
			.ToolTipText(this, &SNativeLicenceChip::Tooltip)
			.AccessibleText(LOCTEXT("ChipTip", "NeoStack licence status. Click to open Account & usage."))
			.OnClicked(this, &SNativeLicenceChip::Clicked)
			[SAssignNew(Label, STextBlock).Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		Source->Changed().AddSP(this, &SNativeLicenceChip::Refresh);
		Refresh();
	}
	~SNativeLicenceChip() override { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true;
		if (Source) Source->Changed().RemoveAll(this);
		OnOpen.Unbind(); View = {}; Label->SetText(FText::GetEmpty()); SetVisibility(EVisibility::Collapsed); Wake.Stop(); Source.Reset();
	}
	const FNativeLicenceChipView& GetView() const { return View; }
	FReply Clicked()
	{
		if (bStopped || !View.bVisible) return FReply::Handled();
		const auto KeepAlive = SharedThis(this);
		OnOpen.ExecuteIfBound();
		return FReply::Handled();
	}
private:
	FText Tooltip() const
	{
		return View.Detail.IsEmpty() ? LOCTEXT("ChipTip", "NeoStack licence status. Click to open Account & usage.")
			: FText::Format(LOCTEXT("ChipTooltip", "{Detail}\n\nClick to open Account & usage."), FFormatNamedArguments{{TEXT("Detail"), View.Detail}});
	}
	void Refresh()
	{
		if (bStopped) return;
		FNativeLicenceChipView Next = FormatNativeLicenceChip(Source->Read());
		if (View == Next) return;
		View = MoveTemp(Next);
		Label->SetText(View.Label);
		Label->SetColorAndOpacity(View.bAttention ? FStyleColors::Warning : FSlateColor::UseSubduedForeground());
		SetVisibility(View.bVisible ? EVisibility::Visible : EVisibility::Collapsed);
		Wake.Request();
	}
	TSharedPtr<INativeLicenceSource> Source;
	FSimpleDelegate OnOpen;
	bool bStopped = false;
	FNativeLicenceChipView View;
	TSharedPtr<SButton> Button;
	TSharedPtr<STextBlock> Label;
	FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeLicenceChip(FSimpleDelegate OnOpenAccount)
{ return SNew(SNativeLicenceChip, MakeShared<FLiveLicenceSource>(), MoveTemp(OnOpenAccount)); }
void ShutdownNativeLicenceChip(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeLicenceChip>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeLicenceChipForTest(const TSharedRef<INativeLicenceSource>& Source, FSimpleDelegate OnOpenAccount)
{ return SNew(SNativeLicenceChip, Source, MoveTemp(OnOpenAccount)); }
FNativeLicenceChipView NativeLicenceChipViewForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeLicenceChip>(Widget)->GetView(); }
bool ClickNativeLicenceChipForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeLicenceChip>(Widget)->Clicked().IsEventHandled(); }
#endif
}

#undef LOCTEXT_NAMESPACE
