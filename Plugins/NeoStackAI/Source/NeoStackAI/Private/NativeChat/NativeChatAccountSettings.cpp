// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAccountSettings.h"
#include "NativeChat/NativeChatAccountProjects.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "NeoGatewayClient.h"
#include "EntitlementClient.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAccountSettings"

namespace NeoStackNativeChat
{
namespace
{
FText Percent(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
{
	double Value;
	return Object && Object->TryGetNumberField(Key, Value) && FMath::IsFinite(Value) && Value >= 0
		? FText::Format(LOCTEXT("PercentUsed", "{Percent}% used"), FFormatNamedArguments{{TEXT("Percent"), FText::AsNumber(FMath::RoundToDouble(Value))}}) : LOCTEXT("UnavailableValue", "Unavailable");
}
FText CreditBalance(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
{
	double Value;
	const auto Field = Object ? Object->TryGetField(Key) : TSharedPtr<FJsonValue>();
	// A reported balance can be negative. Keep the server value; absent or
	// malformed numbers must not become a fabricated zero or computed total.
	FNumberFormattingOptions Money; Money.SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(2).SetUseGrouping(false);
	return Field && Field->Type == EJson::Number && Field->TryGetNumber(Value) && FMath::IsFinite(Value)
		? FText::Format(LOCTEXT("UsdAmount", "${Amount} USD"), FFormatNamedArguments{{TEXT("Amount"), FText::AsNumber(Value, &Money)}}) : LOCTEXT("UnavailableValue", "Unavailable");
}
}

FNativeAccountSummary ParseNativeAccountSummary(const FString& Json)
{
	FNativeAccountSummary Result;
	Result.Plan = LOCTEXT("UnavailableValue", "Unavailable");
	Result.Usage = LOCTEXT("UsageUnavailable", "Usage unavailable");
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return Result;
	FString Plan;
	Root->TryGetStringField(TEXT("planName"), Plan);
	if (Plan.IsEmpty()) Root->TryGetStringField(TEXT("plan"), Plan);
	if (!Plan.IsEmpty()) Result.Plan = FText::FromString(Plan);
	const TSharedPtr<FJsonObject>* Credits = nullptr;
	if (Root->TryGetObjectField(TEXT("credits"), Credits))
	{
		Result.CreditTotal = CreditBalance(*Credits, TEXT("total"));
		Result.Credits = FText::Format(LOCTEXT("CreditBalances", "Credits: {Total}\nSubscription: {Subscription}\nPermanent: {Permanent}"),
			FFormatNamedArguments{{TEXT("Total"), Result.CreditTotal}, {TEXT("Subscription"), CreditBalance(*Credits, TEXT("subscriptionBalanceUsd"))}, {TEXT("Permanent"), CreditBalance(*Credits, TEXT("permanentBalanceUsd"))}});
	}
	const TSharedPtr<FJsonObject>* Usage = nullptr;
	if (Root->TryGetObjectField(TEXT("usage"), Usage))
	{
		Result.Usage = Percent(*Usage, TEXT("usedPercent"));
		(*Usage)->TryGetStringField(TEXT("resetsAt"), Result.Reset);
	}
	else if (const TSharedPtr<FJsonObject>* Quota = nullptr; Root->TryGetObjectField(TEXT("quota"), Quota))
	{
		const TSharedPtr<FJsonObject>* Window = nullptr;
		const FText Period = (*Quota)->TryGetObjectField(TEXT("period"), Window) ? Percent(*Window, TEXT("percent")) : LOCTEXT("UnavailableValue", "Unavailable");
		Window = nullptr;
		const FText Burst = (*Quota)->TryGetObjectField(TEXT("burst"), Window) ? Percent(*Window, TEXT("percent")) : LOCTEXT("UnavailableValue", "Unavailable");
		Result.Usage = FText::Format(LOCTEXT("QuotaWindows", "Period: {Period}  |  Burst: {Burst}"), FFormatNamedArguments{{TEXT("Period"), Period}, {TEXT("Burst"), Burst}});
	}
	return Result;
}

bool ParseNativeAccountOrganizations(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<TSharedPtr<FNativeAccountOrganization>>& Out)
{
	Out.Reset(); TSet<FString> Ids;
	TArray<TSharedPtr<FNativeAccountOrganization>> Parsed;
	for (const auto& Value : Values)
	{
		if (!Value || Value->Type != EJson::Object) return false;
		const auto Object = Value->AsObject(); auto Row = MakeShared<FNativeAccountOrganization>();
		if (!Object->TryGetStringField(TEXT("id"), Row->Id) || Row->Id.TrimStartAndEnd().IsEmpty() || Ids.Contains(Row->Id)) return false;
		Ids.Add(Row->Id); Object->TryGetStringField(TEXT("name"), Row->Name); Object->TryGetStringField(TEXT("role"), Row->Role);
		if (Row->Name.IsEmpty()) Object->TryGetStringField(TEXT("slug"), Row->Name);
		if (Row->Name.IsEmpty()) Row->Name = Row->Id;
		Parsed.Add(MoveTemp(Row));
	}
	Out = MoveTemp(Parsed); return true;
}

class SNativeAccountSettings : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAccountSettings) {} SLATE_END_ARGS()
	void Construct(const FArguments&)
	{
		const auto& Design = FNativeChatDesign::Get();
		const TWeakPtr<SNativeAccountSettings> Weak = SharedThis(this);
		FNativeDesignAction SignIn;
		SignIn.Label = LOCTEXT("SignInada2e9", "Sign in"); SignIn.Emphasis = ENativeDesignEmphasis::Primary;
		SignIn.Tag = "NativeSettings.Account.SignIn";
		SignIn.IsEnabled = TAttribute<bool>::CreateLambda([Weak]
		{
			const auto Self = Weak.Pin(); if (!Self) return false;
			const auto& State = Auth().GetState(); return !Self->bBusy && State.Status == ENeoStackAuthStatus::SignedOut && !State.bUnreachable;
		});
		SignIn.OnClicked = FOnClicked::CreateSPLambda(this, [] { Auth().SignIn(); return FReply::Handled(); });
		FNativeDesignAction SignOut;
		SignOut.Label = LOCTEXT("SignOutdc1649", "Sign out"); SignOut.Emphasis = ENativeDesignEmphasis::Quiet;
		SignOut.Tag = "NativeSettings.Account.SignOut";
		SignOut.IsEnabled = TAttribute<bool>::CreateLambda([Weak]
		{
			if (!Weak.IsValid()) return false;
			const auto& State = Auth().GetState(); return State.Status != ENeoStackAuthStatus::SignedOut || State.bUnreachable;
		});
		SignOut.OnClicked = FOnClicked::CreateSPLambda(this, [this] { CancelRequest(); Auth().SignOut(); return FReply::Handled(); });
		FNativeDesignAction RefreshAccess;
		RefreshAccess.Label = LOCTEXT("Refresh56e3ba", "Refresh"); RefreshAccess.Tag = "NativeSettings.Account.RefreshAccess";
		RefreshAccess.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->IsSignedIn() && !Auth().IsEntitlementPending(); });
		RefreshAccess.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Auth().RefreshEntitlement(); Refresh(); return FReply::Handled(); });
		FNativeDesignAction ReloadOrganizations;
		ReloadOrganizations.Label = LOCTEXT("Reloadcce715", "Reload"); ReloadOrganizations.Tag = "NativeSettings.Account.ReloadOrganizations";
		ReloadOrganizations.IsEnabled = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bBusy && Self->IsSignedIn(); });
		ReloadOrganizations.OnClicked = FOnClicked::CreateSPLambda(this, [this] { LoadOrganizations(); return FReply::Handled(); });

		const auto SignInButton = MakeNativeDesignAction(MoveTemp(SignIn));
		SignInButton->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && Auth().GetState().Status == ENeoStackAuthStatus::SignedOut && !Auth().GetState().bUnreachable ? EVisibility::Visible : EVisibility::Collapsed; }));
		const auto SignOutButton = MakeNativeDesignAction(MoveTemp(SignOut),
			SNew(STextBlock).Font(Design.LabelFont).ColorAndOpacity(FSlateColor::UseForeground()).Text_Lambda([Weak]
			{ return (Weak.IsValid() && Auth().GetState().Status == ENeoStackAuthStatus::SigningIn ? LOCTEXT("CancelSignIne5bd75", "Cancel sign-in") : LOCTEXT("SignOutdc1649", "Sign out")); }));
		SignOutButton->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak]
		{ return Weak.IsValid() && (Auth().GetState().Status != ENeoStackAuthStatus::SignedOut || Auth().GetState().bUnreachable) ? EVisibility::Visible : EVisibility::Collapsed; }));
		const auto RefreshButton = MakeNativeDesignAction(MoveTemp(RefreshAccess));
		RefreshButton->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && Self->IsSignedIn() ? EVisibility::Visible : EVisibility::Collapsed; }));


		const auto Details = SNew(SVerticalBox);
		Details->AddSlot().AutoHeight()[SNew(STextBlock).Font(Design.HelperFont).AutoWrapText(true)
			.Text(LOCTEXT("ConnectedAppsManageTheirOwnSubscriptionsOrganizationChangesRecon5e5bad", "Connected apps manage their own subscriptions. Organization changes reconnect remote control; running mirrored chats continue locally."))];
		Details->AddSlot().AutoHeight().Padding(0,12,0,0)[SAssignNew(Usage, STextBlock).Tag("NativeSettings.Account.Usage").Font(Design.HelperFont).AutoWrapText(true)];
		Details->AddSlot().AutoHeight().Padding(0,12,0,0)[SAssignNew(Operation, STextBlock).Tag("NativeSettings.Account.Operation").Font(Design.HelperFont).AutoWrapText(true)];
		Details->AddSlot().AutoHeight().Padding(0,12,0,0)[SNew(STextBlock).Font(Design.HelperFont).AutoWrapText(true).Text_Lambda([this] { return AccountDetail; })];
		ProjectLinking = BuildNativeAccountProjectLinking([Details](TSharedRef<SWidget> Detail) { Details->AddSlot().AutoHeight().Padding(0,12,0,0)[Detail]; });
		const auto OrganizationPicker = SNew(SBox).WidthOverride(112)[SAssignNew(Organizations, SComboBox<TSharedPtr<FNativeAccountOrganization>>).Tag("NativeSettings.Account.Organizations").OptionsSource(&Rows).MaxListHeight(220)
			.IsEnabled_Lambda([Weak] { const auto Self = Weak.Pin(); return Self && !Self->bBusy && Self->IsSignedIn(); })
			.OnGenerateWidget_Lambda([](TSharedPtr<FNativeAccountOrganization> Row)
			{
				return SNew(SBox).WidthOverride(240)
					[SNew(STextBlock).Font(FNativeChatDesign::Get().BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text(FText::FromString(Row ? Row->Name + (Row->Role.IsEmpty() ? FString() : TEXT(" — ") + Row->Role) : FString()))
						.ToolTipText(FText::FromString(Row ? Row->Name + TEXT(" · ") + Row->Role : FString()))];
			})
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeAccountOrganization> Row, ESelectInfo::Type Type) { if (Row && Type != ESelectInfo::Direct && !bBusy && Row->Id != Auth().GetActiveOrgId()) LoadOrganizations(Row->Id); }) NSAI_DESIGN_UPDATE_ATTRIBUTES
			[SAssignNew(OrganizationLabel, STextBlock).Font(Design.BodyFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
		const auto Content = SNew(SVerticalBox);
		Content->AddSlot().AutoHeight().Padding(0,0,0,12)[MakeNativeDesignHeading(LOCTEXT("Account85dfa3", "Account"))];
		const auto RefreshRow = Row(LOCTEXT("AccountData279d63", "Account data"), LOCTEXT("CheckAccessAndUsagec868cc", "Check access and usage"), RefreshButton);
		RefreshRow->SetVisibility(TAttribute<EVisibility>::CreateLambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && Self->IsSignedIn() ? EVisibility::Visible : EVisibility::Collapsed; }));
		Content->AddSlot().AutoHeight()[MakeNativeDesignGroup({
			Row(LOCTEXT("Profileff4fc0", "Profile"), LOCTEXT("YourNeostackIdentity6581dd", "Your NeoStack identity"), Value(Profile, "NativeSettings.Account.Profile")),
			Row(LOCTEXT("Access2f81a2", "Access"), LOCTEXT("AccountConnection589c35", "Account connection"), MakeNativeDesignStatusChip(Value(Account, "NativeSettings.Account.Status"), ENativeDesignIcon::Person)),
			Row(LOCTEXT("SignIn4cd5be", "Sign-in"), LOCTEXT("ManageThisEditorSAccount0cce89", "Manage this editor's account"), SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SignInButton] + SHorizontalBox::Slot().AutoWidth()[SignOutButton]),
			RefreshRow })];
		const auto AccountContent = SNew(SVerticalBox).Visibility_Lambda([Weak]
		{ const auto Self = Weak.Pin(); return Self && (Self->IsSignedIn() || Auth().GetState().bUnreachable) ? EVisibility::Visible : EVisibility::Collapsed; });
		AccountContent->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,12)[MakeNativeDesignHeading(LOCTEXT("PlanAndUsaged94552", "Plan and usage"))];
		AccountContent->AddSlot().AutoHeight()[MakeNativeDesignGroup({
			Row(LOCTEXT("Planae2f98", "Plan"), LOCTEXT("CurrentSubscription6e5eaf", "Current subscription"), Value(PlanValue, "NativeSettings.Account.Plan")),
			Row(LOCTEXT("Usage0bb186", "Usage"), LOCTEXT("ReportedAllowanceUsed769fc5", "Reported allowance used"), Value(UsageValue, "NativeSettings.Account.UsageValue")),
			Row(LOCTEXT("Creditsbfac50", "Credits"), LOCTEXT("ReportedCreditBalance17456c", "Reported credit balance"), Value(CreditsValue, "NativeSettings.Account.Credits")) })];
		AccountContent->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,12)[MakeNativeDesignHeading(LOCTEXT("Organization519255", "Organization"))];
		AccountContent->AddSlot().AutoHeight()[MakeNativeDesignGroup({
			Row(LOCTEXT("Organization519255", "Organization"), LOCTEXT("WorkspaceMembershipffe293", "Workspace membership"), OrganizationPicker),
			Row(LOCTEXT("Membershipse351fc", "Memberships"), LOCTEXT("CheckAvailableOrganizationse3d5b3", "Check available organizations"), MakeNativeDesignAction(MoveTemp(ReloadOrganizations))),
			Row(LOCTEXT("Statusbae7d5", "Status"), LOCTEXT("MembershipVerificationc5c9e1", "Membership verification"), MakeNativeDesignStatusChip(Value(OperationSummary, "NativeSettings.Account.OperationSummary"), ENativeDesignIcon::Info)) })];
		AccountContent->AddSlot().AutoHeight().Padding(0,Design.SectionGap,0,0)[ProjectLinking.ToSharedRef()];
		Content->AddSlot().AutoHeight()[AccountContent];
		Content->AddSlot().AutoHeight().Padding(0,12,0,0)[MakeNativeDesignDetails(Details, "NativeSettings.Account.Details")];
		ChildSlot[SNew(SScrollBox).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll) + SScrollBox::Slot()[Content]];

		AuthHandle = Auth().OnStateChanged.AddSP(this, &SNativeAccountSettings::Refresh);
		AccountHandle = FEntitlementClient::Get().OnAccountChanged().AddSP(this, &SNativeAccountSettings::Refresh);
		RemoteHandle = FNeoGatewayClient::Get().OnRemoteStatusChanged.AddSP(this, &SNativeAccountSettings::Refresh);
		Refresh();
	}
	~SNativeAccountSettings()
	{
		CancelRequest(); Wake.Stop();
		if (ProjectLinking) ShutdownNativeAccountProjectLinking(ProjectLinking.ToSharedRef());
		Auth().OnStateChanged.Remove(AuthHandle);
		FEntitlementClient::Get().OnAccountChanged().Remove(AccountHandle);
		FNeoGatewayClient::Get().OnRemoteStatusChanged.Remove(RemoteHandle);
	}
private:

	TSharedRef<SWidget> Row(FText Title, FText Description, TSharedRef<SWidget> Control)
	{
		return MakeNativeDesignSettingRow(Title, Description, Control,
			ENativeDesignIcon::None, ENativeDesignSettingLayout::CompactHorizontal);
	}
	TSharedRef<SWidget> Value(TSharedPtr<STextBlock>& Target, FName ValueTag, float Width = 112)
	{
		return SNew(SBox).WidthOverride(Width)[SAssignNew(Target, STextBlock).Tag(ValueTag)
			.Font(FNativeChatDesign::Get().BodyFont).WrapTextAt(Width - 2.f).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)];
	}
	void SetOperation(const FText& Label, const FText& Detail = FText())
	{ SetValue(OperationSummary, Label); Operation->SetText(Detail.IsEmpty() ? Label : Detail); }
	void SetValue(const TSharedPtr<STextBlock>& Target, const FText& Text)
	{ Target->SetText(Text); Target->SetToolTipText(Text); }
	static FNeoStackAuthManager& Auth() { return FNeoStackAIModule::GetAuthManager(); }
	bool IsSignedIn() const { return Auth().GetState().Status == ENeoStackAuthStatus::SignedIn; }
	void CancelRequest()
	{
		++Generation; bBusy = false;
		if (auto Timer = Deadline.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		Deadline.Reset();
	}
	void Refresh()
	{
		const auto& State = Auth().GetState();
		const bool bNewSignedInUser = IsSignedIn() && (!bObservedSignedIn || ObservedUser != State.User.Id);
		if (bNewSignedInUser || !IsSignedIn())
		{
			CancelRequest(); Rows.Reset(); Organizations->RefreshOptions(); SetOperation(LOCTEXT("Account22705e738a", "Not checked")); ObservedUser = State.User.Id;
		}
		bObservedSignedIn = IsSignedIn();
		SetValue(Profile, State.User.Name.IsEmpty() ? LOCTEXT("Accounteb95850828", "NeoStack account") : FText::FromString(State.User.Name));
		FText Status = State.bUnreachable ? LOCTEXT("Account281356c941", "Offline — automatic reconnection is in progress") : State.Status == ENeoStackAuthStatus::SigningIn ? LOCTEXT("Accountffad225eee", "Complete sign in in your browser") : IsSignedIn() ? LOCTEXT("Account1b6c524ffb", "Signed in") : LOCTEXT("Account7a18f7f94c", "Sign in to see your plan, usage and project connections.");
		if (IsSignedIn()) Status = FText::Format(LOCTEXT("AccessStatus", "{Status} · {Access}"), FFormatNamedArguments{{TEXT("Status"), Status}, {TEXT("Access"), Auth().IsEntitlementPending() ? LOCTEXT("VerifyingAccess", "Verifying access") : FEntitlementClient::Get().IsEntitled() ? LOCTEXT("AccessVerified", "Access verified") : LOCTEXT("AccessNotVerified", "Access not verified")}});
		if (!State.LastError.IsEmpty()) Status = FText::Format(LOCTEXT("AccountError", "{Status}\n{Error}"), FFormatNamedArguments{{TEXT("Status"), Status}, {TEXT("Error"), FText::FromString(State.LastError.Left(500))}});
		AccountDetail = Status;
		SetValue(Account, State.bUnreachable ? LOCTEXT("Accounte01fa717ba", "Offline") : State.Status == ENeoStackAuthStatus::SigningIn ? LOCTEXT("Account3819f5fe5f", "Signing in") : IsSignedIn() ? (Auth().IsEntitlementPending() ? LOCTEXT("Account97876b8380", "Checking") : FEntitlementClient::Get().IsEntitled() ? LOCTEXT("Accountaed3b8c6a7", "Verified") : LOCTEXT("Accountfbc0fa8650", "Not verified")) : LOCTEXT("Account1b8337c8ac", "Signed out"));
		Account->SetToolTipText(Status);
		const auto Summary = ParseNativeAccountSummary(IsSignedIn() || State.bUnreachable ? FEntitlementClient::Get().GetCachedAccountJson() : FString());
		FText Details = FText::Format(LOCTEXT("AccountUsageDetails", "Plan: {Plan}\n{Usage}"), FFormatNamedArguments{{TEXT("Plan"), Summary.Plan}, {TEXT("Usage"), Summary.Usage}});
		if (!Summary.Reset.IsEmpty()) Details = FText::Format(LOCTEXT("AccountReset", "{Details}\nResets: {Reset}"), FFormatNamedArguments{{TEXT("Details"), Details}, {TEXT("Reset"), FText::FromString(Summary.Reset)}});
		if (!Summary.Credits.IsEmpty()) Details = FText::Format(LOCTEXT("AccountCredits", "{Details}\n\n{Credits}"), FFormatNamedArguments{{TEXT("Details"), Details}, {TEXT("Credits"), Summary.Credits}});
		Details = FText::Format(LOCTEXT("AccountRemote", "{Details}\nRemote: {Remote}"), FFormatNamedArguments{{TEXT("Details"), Details}, {TEXT("Remote"), FText::FromString(FNeoGatewayClient::Get().GetDeviceSocketStatus())}});
		if (State.bUnreachable) Details = FText::Format(LOCTEXT("OfflineAccountDetails", "Last available account information (offline)\n\n{Details}"), FFormatNamedArguments{{TEXT("Details"), Details}});
		Usage->SetText(Details);
		SetValue(PlanValue, Summary.Plan); SetValue(UsageValue, Summary.Usage);
		SetValue(CreditsValue, Summary.CreditTotal.IsEmpty() ? LOCTEXT("UnavailableValue", "Unavailable") : Summary.CreditTotal);
		FString Label = Auth().GetActiveOrgId();
		for (const auto& Row : Rows) if (Row->Id == Label) { Label = Row->Name; break; }
		OrganizationLabel->SetText((Label.IsEmpty() ? LOCTEXT("NoActiveOrganizationee60b7", "No active organization") : FText::FromString(Label)));
		OrganizationLabel->SetToolTipText(FText::FromString(Label));
		ReconcileOrganizationSelection();
		Wake.Request();
		RefreshNativeAccountProjectLinking(ProjectLinking.ToSharedRef());
		if (bNewSignedInUser) LoadOrganizations();
	}
	void ReconcileOrganizationSelection()
	{
		const FString Active = Auth().GetActiveOrgId();
		TSharedPtr<FNativeAccountOrganization> Selected;
		for (const auto& Row : Rows) if (Row->Id == Active) { Selected = Row; break; }
		// A rejected choice must not remain SComboBox's SelectedItem. Otherwise
		// choosing it again emits no event, even though its displayed label reverted.
		Organizations->SetSelectedItem(Selected);
	}
	void LoadOrganizations(const FString& SelectId = FString())
	{
		if (!IsSignedIn() || bBusy) return;
		CancelRequest(); bBusy = true;
		const uint64 Request = Generation; const FString User = Auth().GetState().User.Id, Previous = Auth().GetActiveOrgOverride();
		SetOperation(SelectId.IsEmpty() ? LOCTEXT("Account8f26c6520d", "Loading") : LOCTEXT("Account97876b8380", "Checking")); Wake.Request();
		Deadline = RegisterActiveTimer(30.f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			Deadline.Reset(); ++Generation; bBusy = false;
			ReconcileOrganizationSelection();
			SetOperation(LOCTEXT("Accountedcd363083", "Timed out"), LOCTEXT("Account00c06abe40", "Organization request timed out. Reload to retry.")); Wake.Request(); return EActiveTimerReturnType::Stop;
		}));
		TWeakPtr<SNativeAccountSettings> Weak = SharedThis(this);
		FNeoGatewayClient::Get().FetchOrganizations([Weak, Request, User, Previous, SelectId](bool bOk, const TArray<TSharedPtr<FJsonValue>>& Values, const FString& Error, const FString&)
		{
			auto Self = Weak.Pin(); if (!Self || Self->Generation != Request) return;
			Self->CancelRequest();
			if (!Self->IsSignedIn() || Auth().GetState().User.Id != User || Auth().GetActiveOrgOverride() != Previous)
			{
				Self->SetOperation(LOCTEXT("Account94c263c165", "Account changed"), LOCTEXT("Accountca123a552a", "Account changed. Reload organizations to retry.")); Self->Refresh(); return;
			}
			TArray<TSharedPtr<FNativeAccountOrganization>> Parsed;
			if (!bOk || !ParseNativeAccountOrganizations(Values, Parsed))
			{
				Self->ReconcileOrganizationSelection();
				Self->SetOperation(LOCTEXT("Account8f3e59315c", "Reload failed"), bOk ? LOCTEXT("Account13be71b44b", "Invalid organization response. Reload to retry.") : Error.IsEmpty() ? LOCTEXT("Account6117153d9e", "Could not load organizations. Reload to retry.") : FText::FromString(Error.Left(500)));
				Self->Wake.Request(); return;
			}
			Self->Rows = MoveTemp(Parsed); Self->Organizations->RefreshOptions();
			if (!SelectId.IsEmpty())
			{
				if (Self->Rows.ContainsByPredicate([&SelectId](const auto& Row) { return Row->Id == SelectId; }))
				{
					// Membership is checked before mutation. Entitlement can still deny paid access;
					// that result is displayed separately by Refresh and never presented as switch failure.
					Auth().SetActiveOrgOverride(SelectId);
					Self->SetOperation(LOCTEXT("Accounta733b809d2", "Active"), LOCTEXT("Account9b553390d4", "Organization active for this editor. Access is checked separately."));
				}
				else Self->SetOperation(LOCTEXT("Account2c9c1f7914", "Unavailable"), LOCTEXT("Accountddd6139e80", "Organization membership is no longer available. Choose another organization."));
			}
			else Self->SetOperation(Self->Rows.IsEmpty() ? LOCTEXT("Account58190a8545", "No memberships") : LOCTEXT("Accountf2f8570ddd", "Updated"));
			Self->Refresh();
		});
	}
	FNativeSettingsWake Wake{*this};
	TWeakPtr<FActiveTimerHandle> Deadline;
	uint64 Generation = 0; bool bBusy = false, bObservedSignedIn = false; FString ObservedUser;
	FDelegateHandle AuthHandle, AccountHandle, RemoteHandle;
	TArray<TSharedPtr<FNativeAccountOrganization>> Rows;
	TSharedPtr<SComboBox<TSharedPtr<FNativeAccountOrganization>>> Organizations;
	FText AccountDetail;
	TSharedPtr<STextBlock> Profile, Account, Usage, OrganizationLabel, Operation, PlanValue, UsageValue, CreditsValue, OperationSummary;
	TSharedPtr<SWidget> ProjectLinking;
};
TSharedRef<SWidget> BuildNativeAccountSettings() { return SNew(SNativeAccountSettings).Tag("NativeSettings.Content.Account"); }
}

#undef LOCTEXT_NAMESPACE
