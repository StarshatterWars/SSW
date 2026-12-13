// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatSetupIntent.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPAgentManager.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NativeChatSetupIntent"
namespace NeoStackNativeChat
{
FString ResolveNativeManagedAccountAgent(const FString& RegistryId, const TArray<FACPAgentConfig>& Configs, const TArray<FString>& EnabledIds)
{
	if ((RegistryId != TEXT("codex-acp") && RegistryId != TEXT("claude-acp")) || !EnabledIds.Contains(RegistryId)) return {};
	FString Name;
	for (const auto& Config : Configs)
	{
		if (Config.RegistryId != RegistryId) continue;
		if (!Name.IsEmpty() || Config.bIsBuiltIn || !Config.GatewayProviderId.IsEmpty() || !Config.ExecutablePath.IsEmpty()
			|| Config.AgentName.IsEmpty() || Config.Status != EACPAgentStatus::Available) return {};
		Name = Config.AgentName;
	}
	return Name;
}

FNativeChatSetupIntent::FNativeChatSetupIntent(FReadConfig InRead, FStartChat InStart,
	FSimpleDelegate InShowSetup, FSimpleDelegate InCancel, TFunction<void(const FText&)> InNotice)
	: ReadConfig(MoveTemp(InRead)), StartChat(MoveTemp(InStart)), ShowSetup(MoveTemp(InShowSetup)),
	OnCancel(MoveTemp(InCancel)), Notice(MoveTemp(InNotice)) {}

FName FNativeChatSetupIntent::SetupSection(const FACPAgentConfig& Config)
{
	if (!Config.bIsBuiltIn)
	{
		if (!Config.AgentName.IsEmpty() && Config.AgentName.Len() <= 512 && Config.RegistryId.Len() <= 256
			&& Config.GatewayProviderId.IsEmpty()) return TEXT("Agents");
		return NAME_None;
	}
	if (Config.GatewayProviderId == TEXT("neostack") && Config.RegistryId == TEXT("neostack")) return TEXT("Account");
	if (Config.GatewayProviderId.IsEmpty() && Config.RegistryId.IsEmpty()) return TEXT("Providers");
	return NAME_None;
}

void FNativeChatSetupIntent::Clear()
{
	Target = FACPAgentConfig(); Error = FText::GetEmpty(); ++Generation; OnChanged.Broadcast();
}

void FNativeChatSetupIntent::ChooseAgent(const FString& AgentName)
{
	check(IsInGameThread());
	FACPAgentConfig Config;
	if (!ReadConfig(AgentName, Config) || !Config.AgentName.Equals(AgentName, ESearchCase::CaseSensitive))
	{
		Clear(); Notice(LOCTEXT("MissingAgent", "This agent is no longer available. Choose an agent in New chat.")); return;
	}
	if (Config.Status == EACPAgentStatus::Available)
	{
		const uint64 Choice = Generation + 1; Clear();
		if (Choice == Generation) StartChat(Config.AgentName);
		return;
	}
	if (SetupSection(Config).IsNone())
	{
		Clear(); Notice(LOCTEXT("AgentNotReady", "This agent is not ready. Open Settings to check its setup.")); return;
	}
	// Retain identity only; never retain a provider credential in the setup intent.
	Target = FACPAgentConfig(); Target.AgentName = Config.AgentName; Target.bIsBuiltIn = Config.bIsBuiltIn;
	Target.RegistryId = Config.RegistryId; Target.GatewayProviderId = Config.GatewayProviderId;
	Error = FText::GetEmpty(); const uint64 Choice = ++Generation; OnChanged.Broadcast();
	if (Choice == Generation && HasTarget()) ShowSetup.ExecuteIfBound();
}

bool FNativeChatSetupIntent::ReadTarget(FACPAgentConfig& Out) const
{
	return HasTarget() && ReadConfig(Target.AgentName, Out) && Out.AgentName.Equals(Target.AgentName, ESearchCase::CaseSensitive)
		&& Out.bIsBuiltIn == Target.bIsBuiltIn && Out.RegistryId.Equals(Target.RegistryId, ESearchCase::CaseSensitive)
		&& Out.GatewayProviderId.Equals(Target.GatewayProviderId, ESearchCase::CaseSensitive) && SetupSection(Out) == SetupSection(Target);
}

bool FNativeChatSetupIntent::IsTargetCurrent() const
{ FACPAgentConfig Current; return ReadTarget(Current); }

FNativeChatSetupView FNativeChatSetupIntent::GetView() const
{
	FNativeChatSetupView View; View.AgentName = Target.AgentName; View.RegistryId = Target.RegistryId; View.Section = SetupSection(Target); View.Error = Error;
	if (!HasTarget()) return View;
	View.Title = FText::Format(LOCTEXT("Title", "Start a chat with {0}"), FText::FromString(Target.AgentName));
	FACPAgentConfig Current;
	if (!ReadTarget(Current))
		View.Detail = LOCTEXT("TargetGone", "This agent is no longer available. Cancel setup and choose an agent in New chat.");
	else
	{
		View.bCanStart = Current.Status == EACPAgentStatus::Available;
		View.Detail = View.bCanStart ? LOCTEXT("Configured", "You can now start a chat with this agent.")
			: View.Section == TEXT("Account") ? LOCTEXT("AccountSetup", "Use your NeoStack account to continue.")
			: View.Section == TEXT("Providers") ? LOCTEXT("ProviderSetup", "Choose a provider and add its API key, or configure a local provider.")
			: !Current.StatusMessage.IsEmpty() ? FText::FromString(Current.StatusMessage.Left(512))
			: LOCTEXT("AgentSetup", "Check this agent's configuration and prerequisites below. Sign-in and runtime actions require your choice.");
	}
	return View;
}

bool FNativeChatSetupIntent::Start()
{
	check(IsInGameThread());
	if (!HasTarget()) return false;
	FACPAgentConfig Current;
	if (!ReadTarget(Current) || Current.Status != EACPAgentStatus::Available)
	{
		Error = LOCTEXT("StillNeedsSetup", "Complete this agent's setup before starting a chat."); OnChanged.Broadcast(); return false;
	}
	const uint64 BeforeStart = Generation;
	const FString RequestedAgent = Target.AgentName;
	const bool bStarted = StartChat(RequestedAgent);
	if (BeforeStart != Generation) return bStarted;
	if (bStarted) Clear();
	else { Error = LOCTEXT("StartFailed", "The chat could not be started. Try again, or cancel setup to return to chat."); OnChanged.Broadcast(); }
	return bStarted;
}

void FNativeChatSetupIntent::Cancel()
{
	check(IsInGameThread());
	if (!HasTarget()) return;
	Clear(); OnCancel.ExecuteIfBound();
}

TSharedRef<SWidget> BuildNativeNewChatMenu(TArray<FACPAgentConfig> Configs,
	const TSharedRef<FNativeChatSetupIntent>& Intent, FSimpleDelegate Manage, TAttribute<bool> CanChoose)
{
	FMenuBuilder Menu(true, nullptr);
	Menu.BeginSection(NAME_None, LOCTEXT("ChooseAgent", "New chat with"));
	Configs.Sort([](const FACPAgentConfig& A, const FACPAgentConfig& B) { return A.AgentName < B.AgentName; });
	for (const auto& Config : Configs)
	{
		const bool bAvailable = Config.Status == EACPAgentStatus::Available;
		const FName Section = FNativeChatSetupIntent::SetupSection(Config);
		const bool bSetup = !bAvailable && !Section.IsNone();
		const FText Label = bSetup ? FText::Format(LOCTEXT("SetupMenu", "{0} — Set up…"), FText::FromString(Config.AgentName)) : FText::FromString(Config.AgentName);
		const FText Tip = bAvailable ? FText::FromString(Config.StatusMessage.Left(512)) : bSetup
			? (Section == TEXT("Account") ? LOCTEXT("AccountTip", "Open your NeoStack account settings.")
				: Section == TEXT("Providers") ? LOCTEXT("ProviderTip", "Configure a chat provider.")
				: !Config.StatusMessage.IsEmpty() ? FText::FromString(Config.StatusMessage.Left(512))
				: LOCTEXT("AgentSetupTip", "Open setup and diagnostics for this exact agent."))
			: !Config.StatusMessage.IsEmpty() ? FText::FromString(Config.StatusMessage.Left(512))
			: LOCTEXT("OtherTip", "This agent is not ready. Open Settings to check its setup.");
		Menu.AddMenuEntry(Label, Tip, FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Weak = TWeakPtr<FNativeChatSetupIntent>(Intent), Name = Config.AgentName, CanChoose]
			{ if (CanChoose.Get(true)) if (const auto Owner = Weak.Pin()) Owner->ChooseAgent(Name); }),
			FCanExecuteAction::CreateLambda([bAvailable, bSetup, CanChoose] { return CanChoose.Get(true) && (bAvailable || bSetup); })), NAME_None,
			EUserInterfaceActionType::Button, FName(*(TEXT("NativeChat.NewChat.") + Config.AgentName)));
	}
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(LOCTEXT("Manage", "Manage agents and providers…"), FText(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Manage, CanChoose] { if (CanChoose.Get(true)) Manage.ExecuteIfBound(); }),
		FCanExecuteAction::CreateLambda([CanChoose] { return CanChoose.Get(true); })));
	Menu.EndSection(); return Menu.MakeWidget();
}

class SNativeChatSetupBanner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatSetupBanner) : _ObserveLiveState(true), _AuthSignalOverride(nullptr) {}
		SLATE_ARGUMENT(TSharedPtr<FNativeChatSetupIntent>, Intent)
		SLATE_ARGUMENT(bool, ObserveLiveState)
		SLATE_ARGUMENT(FSimpleMulticastDelegate*, AuthSignalOverride)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		Intent = Args._Intent; const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SNew(SBorder).BorderImage(&Style.UserMessage).Padding(12).Tag("NativeSetup.Banner")
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Title, STextBlock).Font(Style.StrongFont).AutoWrapText(true).Tag("NativeSetup.Title")]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,4)[SAssignNew(Detail, STextBlock).Font(Style.BodyFont).AutoWrapText(true).Tag("NativeSetup.Detail")]
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Error, STextBlock).Font(Style.LabelFont).AutoWrapText(true).Tag("NativeSetup.Error")]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)[SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8,4))
			+ SWrapBox::Slot()[SNew(SBox).MinDesiredHeight(40)[SAssignNew(StartButton, SButton).Tag("NativeSetup.Start").ButtonStyle(&Style.QuietButton)
				.ContentPadding(FMargin(12,6)).Text(LOCTEXT("Start", "Start chat"))
				.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); const auto Pending = Intent; Pending->Start(); return FReply::Handled(); })]]
			+ SWrapBox::Slot()[SNew(SBox).MinDesiredHeight(40)[SNew(SButton).Tag("NativeSetup.Cancel").ButtonStyle(&Style.QuietButton)
				.ContentPadding(FMargin(12,6)).Text(LOCTEXT("Cancel", "Cancel setup"))
				.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); const auto Pending = Intent; Pending->Cancel(); return FReply::Handled(); })]]]]];
		Intent->OnChanged.AddSP(this, &SNativeChatSetupBanner::Refresh);
		if (Args._ObserveLiveState)
		{
			Agents = &FACPAgentManager::Get(); Agents->OnConfigurationChanged.AddSP(this, &SNativeChatSetupBanner::Refresh);
			if (Intent->GetView().Section == TEXT("Account"))
				AuthSignal = &FNeoStackAIModule::GetAuthManager().OnStateChanged;
		}
		if (Args._AuthSignalOverride) AuthSignal = Args._AuthSignalOverride;
		if (AuthSignal) AuthSignal->AddSP(this, &SNativeChatSetupBanner::OnAuthChanged);
		Refresh();
	}
	~SNativeChatSetupBanner()
	{
		Wake.Stop(); if (auto Timer = AuthRefresh.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		AuthRefresh.Reset(); Intent->OnChanged.RemoveAll(this);
		if (Agents) Agents->OnConfigurationChanged.RemoveAll(this);
		if (AuthSignal) AuthSignal->RemoveAll(this);
	}
#if WITH_DEV_AUTOMATION_TESTS
	void FlushAuthForTest()
	{
		if (auto Timer = AuthRefresh.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		DeferredAuthRefresh(0, 0);
	}
#endif
private:
	void OnAuthChanged()
	{
		// Multicast listeners run newest first. The module's earlier listener updates
		// the Cloud cache later in this broadcast; read it on the next Slate pass.
		if (!AuthRefresh.IsValid()) AuthRefresh = RegisterActiveTimer(0, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeChatSetupBanner::DeferredAuthRefresh));
	}
	EActiveTimerReturnType DeferredAuthRefresh(double, float)
	{
		AuthRefresh.Reset(); Refresh(); return EActiveTimerReturnType::Stop;
	}
	void Refresh()
	{
		const auto View = Intent->GetView(); SetVisibility(View.AgentName.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Title->SetText(View.Title); Detail->SetText(View.Detail); Error->SetText(View.Error);
		Error->SetVisibility(View.Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		StartButton->SetEnabled(View.bCanStart); Wake.Request();
	}
	TSharedPtr<FNativeChatSetupIntent> Intent;
	TSharedPtr<STextBlock> Title, Detail, Error;
	TSharedPtr<SButton> StartButton;
	FACPAgentManager* Agents = nullptr;
	FSimpleMulticastDelegate* AuthSignal = nullptr;
	TWeakPtr<FActiveTimerHandle> AuthRefresh;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeChatSetupBanner(const TSharedRef<FNativeChatSetupIntent>& Intent, bool bObserveLiveState)
{
	return SNew(SNativeChatSetupBanner).Intent(Intent).ObserveLiveState(bObserveLiveState);
}
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatSetupAuthBannerForTest(const TSharedRef<FNativeChatSetupIntent>& Intent, FSimpleMulticastDelegate& AuthSignal)
{
	return SNew(SNativeChatSetupBanner).Intent(Intent).ObserveLiveState(false).AuthSignalOverride(&AuthSignal);
}
void FlushNativeChatSetupAuthForTest(const TSharedRef<SWidget>& Banner) { StaticCastSharedRef<SNativeChatSetupBanner>(Banner)->FlushAuthForTest(); }
#endif
}
#undef LOCTEXT_NAMESPACE
