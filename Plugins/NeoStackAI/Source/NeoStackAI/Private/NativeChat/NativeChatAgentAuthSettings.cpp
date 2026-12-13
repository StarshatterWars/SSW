// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Containers/Ticker.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformTime.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatAgentAuthSettings"

namespace NeoStackNativeChat
{
namespace AgentAuth = NeoStackNativeAgentAuth;

FNativeAgentAuthView FormatNativeAgentAuth(const AgentAuth::FSnapshot& Snapshot)
{
	FNativeAgentAuthView View;
	View.Status = Snapshot.Message;
	View.Account = LOCTEXT("Auth3150c453d8", "Sign-in has not been checked.");
	if (Snapshot.AccountState != AgentAuth::EAccountState::Unknown)
	{
		FText Identity = Snapshot.AccountKind == TEXT("none") ? LOCTEXT("ReportedSignedOut", "Signed out") : FText::FromString(Snapshot.AccountLabel.Left(256));
		for (const auto& Part : {Snapshot.AccountEmail.Left(320), Snapshot.AccountPlan.Left(256)})
			if (!Part.IsEmpty()) Identity = FText::Format(LOCTEXT("AccountIdentityPart", "{Identity} · {Part}"), FFormatNamedArguments{{TEXT("Identity"), Identity}, {TEXT("Part"), FText::FromString(Part)}});
		View.Account = FText::Format(Snapshot.AccountState == AgentAuth::EAccountState::Stale
			? LOCTEXT("StaleAccountReport", "Earlier agent report (may be out of date): {Identity}. Account access and a successful request are not verified here.")
			: LOCTEXT("LatestAccountReport", "Last agent report: {Identity}. Account access and a successful request are not verified here."), FFormatNamedArguments{{TEXT("Identity"), Identity}});
	}
	View.Source = Snapshot.EvidenceSource == AgentAuth::EEvidenceSource::SavedChat
		? LOCTEXT("Auth00e8788f48", "Choices are from this saved chat. The agent will check the selected method again when you retry.")
		: Snapshot.EvidenceSource == AgentAuth::EEvidenceSource::CurrentConnection
		? LOCTEXT("Authf76f4268db", "Choices were advertised by the current agent connection.")
		: LOCTEXT("Authc005155c45", "No sign-in choices have been reported. Open a chat with this agent, then use its Sign-in options if sign-in is required.");
	View.SavedChoice = Snapshot.SelectionRevision.IsEmpty() ? LOCTEXT("Auth6299cc2cc0", "Saved choice has not been read.")
		: LOCTEXT("Auth8327dca32d", "No saved choice. An agent with one supported method can choose it automatically.");
	if (Snapshot.SelectedMethodId)
	{
		const auto* Method = Snapshot.Methods.FindByPredicate([&](const AgentAuth::FMethod& Row) { return Row.Id.Equals(*Snapshot.SelectedMethodId, ESearchCase::CaseSensitive); });
		View.SavedChoice = FText::Format(LOCTEXT("SavedMethod", "Saved choice: {Method}"), FFormatNamedArguments{{TEXT("Method"), Method ? FText::FromString(Method->Name.Left(512)) : LOCTEXT("MissingMethod", "not in the reported choices")}});
	}
	View.Recovery = Snapshot.bSaveMayHaveCompleted
		? LOCTEXT("Authf76a652935", "The save may still finish. Refresh before choosing again.")
		: LOCTEXT("Auth827c7d39dd", "Saving changes the next sign-in attempt. Return to the chat and retry when ready; an active account is not switched here.");
	if (Snapshot.State == AgentAuth::EState::Unsupported)
		View.Recovery = LOCTEXT("Auth937a89d5e5", "This runtime does not support sign-in choices. Update the NeoStack plugin/runtime, then reopen these options.");
	else if (Snapshot.State == AgentAuth::EState::Unavailable)
		View.Recovery = LOCTEXT("Authec6f24b749", "Open or resume a chat to start the runtime, then refresh. Opening these options does not launch an agent.");
	return View;
}

class SNativeAgentAuthSettings final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeAgentAuthSettings) {}
		SLATE_ARGUMENT(AgentAuth::FContext, Context)
		SLATE_ARGUMENT(FString, InitialMethodId)
		SLATE_ARGUMENT(TFunction<bool(const AgentAuth::FContext&, const FString&, FString&)>, OnSignIn)
		SLATE_ARGUMENT(TFunction<bool()>, IsCurrent)
		SLATE_ARGUMENT(TSharedPtr<AgentAuth::FOperation>, Operation)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		IsCurrent = Args._IsCurrent; OnSignIn = Args._OnSignIn;
		InitialMethodId = Args._InitialMethodId;
		Operation = Args._Operation ? Args._Operation : AgentAuth::FOperation::Create(Args._Context);
		Operation->SetContext(Args._Context);
		const auto& D = FNativeChatDesign::Get();
		const TWeakPtr<SNativeAgentAuthSettings> Weak = SharedThis(this);
		const auto Layout = MakeShared<FNativeFirstUseLayout>();
		const auto ContentWidth = TAttribute<float>::CreateLambda([Layout] { return Layout->ContentWidth > 0 ? Layout->ContentWidth : FNativeChatDesign::JourneyWidth; });
		auto Action = [this](FText Label, FName ControlTag, ENativeDesignEmphasis Emphasis, TFunction<void()> Execute)
		{
			FNativeDesignAction A; A.Label = Label; A.Tag = ControlTag; A.Emphasis = Emphasis;
			A.OnClicked = FOnClicked::CreateSPLambda(this, [Execute] { Execute(); return FReply::Handled(); });
			return MakeNativeDesignAction(MoveTemp(A));
		};
		FNativeDesignAction SaveAction; SaveAction.Label = (OnSignIn ? LOCTEXT("SignInada2e9", "Sign in") : LOCTEXT("SaveChoice3aec11", "Save choice"));
		SaveAction.Tag = "NativeAuth.Save"; SaveAction.Emphasis = ENativeDesignEmphasis::Primary;
		SaveAction.OnClicked = FOnClicked::CreateSPLambda(this, [this] { Save(); return FReply::Handled(); });
		SaveButton = MakeNativeDesignAction(MoveTemp(SaveAction),
			SAssignNew(SaveLabel, STextBlock).Tag("NativeAuth.PrimaryLabel").Font(D.LabelFont)
				.ColorAndOpacity(FSlateColor::UseForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis));
		ClearButton = Action(LOCTEXT("Auth631c599da3", "Clear choice"), "NativeAuth.Clear", ENativeDesignEmphasis::Secondary, [this] { Clear(); });
		RefreshButton = Action(LOCTEXT("Auth56e3badc4e", "Refresh"), "NativeAuth.Refresh", ENativeDesignEmphasis::Quiet, [this] { Refresh(); });
		CancelButton = Action(LOCTEXT("Auth77dfd2135f", "Cancel"), "NativeAuth.Cancel", ENativeDesignEmphasis::Quiet, [this] { if (Admit()) Operation->Cancel(); });
		const auto DetailText = [&D](TSharedPtr<STextBlock>& Widget, FName ControlTag)
		{
			return SAssignNew(Widget, STextBlock).Tag(ControlTag).Font(D.HelperFont).ColorAndOpacity(D.MutedText)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
		};
		const auto DetailsBody = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[DetailText(Account, "NativeAuth.Account")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[DetailText(Source, "NativeAuth.Source")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[DetailText(SavedChoice, "NativeAuth.SavedChoice")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[DetailText(Recovery, "NativeAuth.Recovery")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[DetailText(Diagnostics, "NativeAuth.Diagnostics")]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0).HAlign(HAlign_Left)[ClearButton.ToSharedRef()];
		Picker = SNew(SComboButton).Tag("NativeAuth.Picker").ButtonStyle(&D.SecondaryButton).ContentPadding(FMargin(12,6))
			.OnGetMenuContent(this, &SNativeAgentAuthSettings::BuildMethods)
			.ButtonContent()[SAssignNew(Choice, STextBlock).Font(D.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
		const auto StatusChip = MakeNativeDesignStatusChip(
			SAssignNew(Status, STextBlock).Tag("NativeAuth.Status").Font(D.HelperFont).ColorAndOpacity(D.Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis),
			TAttribute<ENativeDesignIcon>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->StatusIcon : ENativeDesignIcon::Info; }));
		const auto MethodRow = MakeNativeDesignSettingRow(LOCTEXT("Method883069", "Method"), LOCTEXT("SignInType44c908", "Sign-in type"), Picker.ToSharedRef(),
			ENativeDesignIcon::Person, ENativeDesignSettingLayout::SingleLineHorizontal, ContentWidth);
		const auto Body = SNew(SVerticalBox).Tag("NativeAuth.Content")
			+ SVerticalBox::Slot().AutoHeight()[MakeNativeDesignHeading((OnSignIn ? LOCTEXT("ConnectYourAccount9f431f", "Connect your account") : LOCTEXT("SignInOptionsc4e348", "Sign-in options")), {}, ENativeDesignIcon::Person, ContentWidth)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,0)[StatusChip]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[MakeNativeDesignGroup({MethodRow})]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[SaveButton.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SettingRowGap,0,0)[MakeNativeDesignActionGroup(RefreshButton.ToSharedRef(), CancelButton.ToSharedRef(), SNullWidget::NullWidget)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,D.SectionGap,0,0)[MakeNativeDesignDetails(DetailsBody, "NativeAuth.Details")];
		const auto Bar = SNew(SScrollBar).Thickness(FVector2D(NativeFirstUseScrollbarThickness));
		// The FArguments form of ScrollbarDisabledVisibility is UE 5.8-only; the setter exists on 5.5+.
		Bar->SetScrollbarDisabledVisibility(EVisibility::Hidden);
		const auto Scroll = SNew(SScrollBox).ExternalScrollbar(Bar).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll)
			+ SScrollBox::Slot().HAlign(OnSignIn ? HAlign_Center : HAlign_Fill)
			[SNew(SBox).WidthOverride_Lambda([ContentWidth] { return FOptionalSize(ContentWidth.Get()); })[Body]];
		ChildSlot[MakeNativeFirstUseViewport(SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Scroll]
			+ SHorizontalBox::Slot().AutoWidth().Padding(NativeFirstUseScrollbarMargin,0)
				[SNew(SBox).WidthOverride(NativeFirstUseScrollbarThickness)[Bar]], Layout,
			OnSignIn ? FNativeChatDesign::JourneyWidth : TNumericLimits<float>::Max(), OnSignIn ? .2f : 0.f)];
		Operation->OnChanged.AddSP(this, &SNativeAgentAuthSettings::UpdateView);
		UpdateView();
		if (bStopped) return;
		// This does not issue a request or wake Slate. It expires the finite
		// request and clears stale account evidence if the host disconnects.
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SNativeAgentAuthSettings::Poll), 1.0f);
		Refresh();
	}
	~SNativeAgentAuthSettings() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; SignInPhase = ESignInPhase::Idle; OnSignIn = {}; SetEnabled(false);
		if (Ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset(); Wake.Stop();
		Operation->OnChanged.RemoveAll(this); Operation->Cancel();
	}
	void SetContext(const AgentAuth::FContext& Context)
	{
		if (!Admit()) return;
		const AgentAuth::FContext Previous = Operation->GetSnapshot().Context;
		if (!(Context == Previous)) InitialMethodId.Reset();
		Operation->SetContext(Context);
		if (Operation->GetSnapshot().Context == Previous) return;
		SignInPhase = ESignInPhase::Idle; bHandedOff = false; AdmissionError = FText(); DraftId.Reset(); Refresh();
	}
	bool Select(const FString& Id)
	{
		if (!Admit() || Operation->GetSnapshot().IsPending()) return false;
		const auto* Method = FindMethod(Id);
		if (!Method || !Method->bExecutable) return false;
		InitialMethodId.Reset(); DraftId = Id; UpdateView(); return true;
	}
	bool Save()
	{
		if (!Admit() || !CanSaveDraft()) return false;
		AdmissionError = FText();
		const auto KeepAlive = SharedThis(this);
		if (OnSignIn)
		{
			const auto& S = Operation->GetSnapshot();
			SignInContext = S.Context; SignInMethod = DraftId.GetValue(); SignInHost = S.HostInstanceId;
			SignInConnection = S.ConnectionGeneration; SignInPhase = ESignInPhase::Saving;
		}
		const bool Accepted = Operation->Save(DraftId);
		if (!Accepted) SignInPhase = ESignInPhase::Idle;
		return Accepted;
	}
	void Clear()
	{
		if (Admit() && !Operation->GetSnapshot().IsPending() && Operation->GetSnapshot().bCanSave
			&& Operation->GetSnapshot().SelectedMethodId) Operation->Save({});
	}
private:
	bool Admit()
	{
		if (bStopped) return false;
		if (IsCurrent && !IsCurrent()) { Shutdown(); return false; }
		return true;
	}
	void Refresh() { if (Admit()) Operation->Refresh(); }
	const AgentAuth::FMethod* FindMethod(const FString& Id) const
	{ return Operation->GetSnapshot().Methods.FindByPredicate([&](const AgentAuth::FMethod& Row) { return Row.Id.Equals(Id, ESearchCase::CaseSensitive); }); }
	bool CanSaveDraft() const
	{
		const auto& Snapshot = Operation->GetSnapshot();
		const auto* Method = DraftId ? FindMethod(*DraftId) : nullptr;
		return !bHandedOff && SignInPhase == ESignInPhase::Idle && Snapshot.bCanSave && !Snapshot.IsPending() && Method && Method->bExecutable
			&& (OnSignIn || !Snapshot.SelectedMethodId || !Snapshot.SelectedMethodId->Equals(Method->Id, ESearchCase::CaseSensitive));
	}
	void UpdateView()
	{
		const auto KeepAlive = SharedThis(this);
		if (!Admit()) return;
		const auto& Snapshot = Operation->GetSnapshot();
		if (DraftId && !FindMethod(*DraftId)) DraftId.Reset();
		// An explicit subscription route may replace a saved API-key preference,
		// but only once and only with an executable method the adapter advertised.
		if (!InitialMethodId.IsEmpty() && Snapshot.State == AgentAuth::EState::Ready)
		{
			const auto* Initial = FindMethod(InitialMethodId);
			if (OnSignIn && Initial && Initial->bExecutable) DraftId = Initial->Id;
			InitialMethodId.Reset();
		}
		if (!DraftId && Snapshot.SelectedMethodId && FindMethod(*Snapshot.SelectedMethodId)) DraftId = Snapshot.SelectedMethodId;
		if (OnSignIn && !DraftId && !Snapshot.SelectedMethodId && Snapshot.Context.ProviderId == TEXT("codex"))
		{
			const auto* ChatGPT = FindMethod(TEXT("chat-gpt"));
			if (ChatGPT && ChatGPT->bExecutable) DraftId = ChatGPT->Id;
		}
		if (SignInPhase != ESignInPhase::Idle && !Snapshot.IsPending())
		{
			const bool Matches = Snapshot.State == AgentAuth::EState::Ready && Snapshot.Context == SignInContext
				&& Snapshot.HostInstanceId.Equals(SignInHost, ESearchCase::CaseSensitive)
				&& Snapshot.ConnectionGeneration.Equals(SignInConnection, ESearchCase::CaseSensitive)
				&& Snapshot.SelectedMethodId && Snapshot.SelectedMethodId->Equals(SignInMethod, ESearchCase::CaseSensitive)
				&& !Snapshot.bSaveMayHaveCompleted && Snapshot.bCanSave;
			const auto* ConfirmedMethod = FindMethod(SignInMethod);
			if (!Matches || !ConfirmedMethod || !ConfirmedMethod->bExecutable) SignInPhase = ESignInPhase::Idle;
			else if (SignInPhase == ESignInPhase::Saving)
			{
				SignInRevision = Snapshot.SelectionRevision; SignInPhase = ESignInPhase::Reading;
				// Validate the original transport before starting the readback.
				Operation->Poll(FPlatformTime::Seconds());
				if (SignInPhase == ESignInPhase::Reading && !Operation->Refresh()) SignInPhase = ESignInPhase::Idle;
				return;
			}
			else if (Snapshot.SelectionRevision.Equals(SignInRevision, ESearchCase::CaseSensitive))
			{
				SignInPhase = ESignInPhase::Idle; bHandedOff = true;
				Status->SetText(LOCTEXT("StartingSignIn5ea7cf", "Starting sign-in…")); SaveButton->SetEnabled(false);
				Wake.Request();
				const auto Callback = OnSignIn; const auto Context = SignInContext; const auto MethodId = SignInMethod;
				FString Error;
				const bool Accepted = Admit() && Callback && Callback(Context, MethodId, Error);
				// The callback may close this pane or change its target synchronously.
				if (!Accepted && Admit() && Operation->GetSnapshot().Context == Context && bHandedOff)
				{
					bHandedOff = false;
					AdmissionError = Error.IsEmpty() ? LOCTEXT("SignInDidNotStart", "Sign-in could not start. Try again.") : FText::FromString(Error.Left(1200));
					UpdateView();
				}
				return;
			}
			else SignInPhase = ESignInPhase::Idle;
		}
		const auto View = FormatNativeAgentAuth(Snapshot);
		const bool Failed = !AdmissionError.IsEmpty() || Snapshot.State == AgentAuth::EState::Rejected || Snapshot.State == AgentAuth::EState::Unconfirmed;
		const FText ShortStatus = Failed ? LOCTEXT("Auth042c862e44", "Try again") : Snapshot.State == AgentAuth::EState::Saving ? LOCTEXT("Autha51d4cfc58", "Saving choice…")
			: Snapshot.State == AgentAuth::EState::Loading ? LOCTEXT("Authc91a667733", "Checking options…") : Snapshot.State == AgentAuth::EState::Unsupported ? LOCTEXT("Authf440d8803b", "Update required")
			: Snapshot.State == AgentAuth::EState::Unavailable ? LOCTEXT("Auth0a773fcc4c", "Runtime unavailable") : Snapshot.State == AgentAuth::EState::Ready
				? Snapshot.Methods.IsEmpty() ? LOCTEXT("Authcefc549c38", "No methods available") : OnSignIn ? LOCTEXT("Auth26c59e1d4e", "Ready to sign in") : LOCTEXT("Authc1c037a31b", "Options ready") : LOCTEXT("Auth22705e738a", "Not checked");
		StatusIcon = Failed || Snapshot.State == AgentAuth::EState::Unsupported || Snapshot.State == AgentAuth::EState::Unavailable ? ENativeDesignIcon::Warning : ENativeDesignIcon::Info;
		Status->SetText(ShortStatus);
		const auto SetDetail = [](const TSharedPtr<STextBlock>& Widget, const FText& Value)
		{ Widget->SetText(Value); Widget->SetToolTipText(Value); };
		SetDetail(Account, View.Account); SetDetail(Source, View.Source); SetDetail(SavedChoice, View.SavedChoice);
		SetDetail(Recovery, OnSignIn && Snapshot.State == AgentAuth::EState::Ready ? LOCTEXT("Authb02a3a4802", "Choose a method, then sign in to continue this chat.") : View.Recovery);
		SetDetail(Diagnostics, AdmissionError.IsEmpty() ? View.Status : AdmissionError);
		Status->SetToolTipText(Diagnostics->GetText());
		const auto* Method = DraftId ? FindMethod(*DraftId) : nullptr;
		const auto ActionLabel = (OnSignIn
			? (Method && Method->Id == TEXT("chat-gpt") && Snapshot.Context.ProviderId == TEXT("codex")
				? LOCTEXT("ContinueWithChatgpt488cd0", "Continue with ChatGPT") : LOCTEXT("SignInada2e9", "Sign in")) : LOCTEXT("SaveChoice3aec11", "Save choice"));
		SaveLabel->SetText(ActionLabel); SaveButton->SetToolTipText(ActionLabel);
		Choice->SetText((Method ? FText::FromString(Method->Name) : LOCTEXT("ChooseASignInMethod6410f2", "Choose a sign-in method")));
		Choice->SetToolTipText((Method ? FText::FromString(Method->Name + TEXT("\n") + Method->Description) : LOCTEXT("ChooseASignInMethod6410f2", "Choose a sign-in method")));
		Picker->SetEnabled(!bHandedOff && !Snapshot.IsPending() && Snapshot.bCanSave && !Snapshot.Methods.IsEmpty());
		SaveButton->SetEnabled(CanSaveDraft());
		ClearButton->SetEnabled(!bHandedOff && !Snapshot.IsPending() && Snapshot.bCanSave && Snapshot.SelectedMethodId.IsSet());
		RefreshButton->SetEnabled(!Snapshot.IsPending());
		CancelButton->SetVisibility(Snapshot.IsPending() ? EVisibility::Visible : EVisibility::Hidden);
		Wake.Request();
	}
	TSharedRef<SWidget> BuildMethods()
	{
		FMenuBuilder Menu(true, nullptr);
		for (const auto& Method : Operation->GetSnapshot().Methods)
		{
			const FText Label = Method.bExecutable ? FText::FromString(Method.Name) : FText::Format(LOCTEXT("UnsupportedMethod", "{Method} (not supported here)"), FFormatNamedArguments{{TEXT("Method"), FText::FromString(Method.Name)}});
			Menu.AddMenuEntry(FUIAction(FExecuteAction::CreateSPLambda(this, [this, Id=Method.Id] { Select(Id); }),
				FCanExecuteAction::CreateLambda([CanExecute=Method.bExecutable] { return CanExecute; })),
				SNew(SBox).WidthOverride(240)[MakeNativeDesignOptionCopy(Label,
					(Method.Description.IsEmpty() ? LOCTEXT("UseThisSignInMethod7db002", "Use this sign-in method.") : FText::FromString(Method.Description)),
					NativeDesignIconBrush(Method.Kind == AgentAuth::EMethodKind::Terminal ? ENativeDesignIcon::Terminal : ENativeDesignIcon::Person))],
				NAME_None, FText::Format(LOCTEXT("MethodDescription", "{Method}\n{Description}"), FFormatNamedArguments{{TEXT("Method"), Label}, {TEXT("Description"), FText::FromString(Method.Description)}}));
		}
		return SNew(SBox).MaxDesiredWidth(400)[Menu.MakeWidget()];
	}
	bool Poll(float)
	{ if (!Admit()) return false; Operation->Poll(FPlatformTime::Seconds()); return true; }
	enum class ESignInPhase : uint8 { Idle, Saving, Reading };
	ESignInPhase SignInPhase = ESignInPhase::Idle;
	bool bHandedOff = false;
	AgentAuth::FContext SignInContext;
	FString SignInMethod, SignInHost, SignInConnection, SignInRevision; FText AdmissionError;
	TFunction<bool(const AgentAuth::FContext&, const FString&, FString&)> OnSignIn;
	TFunction<bool()> IsCurrent;
	TSharedPtr<AgentAuth::FOperation> Operation;
	TOptional<FString> DraftId;
	FString InitialMethodId;
	ENativeDesignIcon StatusIcon = ENativeDesignIcon::Info;
	bool bStopped = false;
	FTSTicker::FDelegateHandle Ticker;
	FNativeSettingsWake Wake{*this};
	TSharedPtr<STextBlock> Status, Account, Source, SavedChoice, Choice, Recovery, Diagnostics, SaveLabel;
	TSharedPtr<SComboButton> Picker;
	TSharedPtr<SButton> SaveButton, ClearButton, RefreshButton, CancelButton;
};

TSharedRef<SWidget> BuildNativeAgentAuthSettings(const AgentAuth::FContext& Context, TSharedPtr<AgentAuth::FOperation> Operation, TFunction<bool()> IsCurrent, TFunction<bool(const AgentAuth::FContext&, const FString&, FString&)> OnSignIn, FString InitialMethodId)
{ return SNew(SNativeAgentAuthSettings).Context(Context).Operation(MoveTemp(Operation)).IsCurrent(MoveTemp(IsCurrent)).OnSignIn(MoveTemp(OnSignIn)).InitialMethodId(MoveTemp(InitialMethodId)).Tag("NativeAuth.Panel"); }
void SetNativeAgentAuthContext(const TSharedRef<SWidget>& Widget, const AgentAuth::FContext& Context)
{ StaticCastSharedRef<SNativeAgentAuthSettings>(Widget)->SetContext(Context); }
void ShutdownNativeAgentAuthSettings(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAgentAuthSettings>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
bool SelectNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget, const FString& MethodId)
{ return StaticCastSharedRef<SNativeAgentAuthSettings>(Widget)->Select(MethodId); }
bool SaveNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeAgentAuthSettings>(Widget)->Save(); }
void ClearNativeAgentAuthMethodForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeAgentAuthSettings>(Widget)->Clear(); }
#endif
}

#undef LOCTEXT_NAMESPACE
