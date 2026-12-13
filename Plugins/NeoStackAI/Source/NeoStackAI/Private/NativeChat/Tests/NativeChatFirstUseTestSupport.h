// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/NativeChatSetupIntent.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat::FirstUseTests
{
inline TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag, int32 Remaining = 2000)
{
	if (--Remaining < 0 || !Root->GetVisibility().IsVisible()) return {};
	if (Root->GetTag() == Tag) return Root;
	auto* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Match = Find(Children->GetChildAt(Index), Tag, Remaining)) return Match;
	return {};
}
inline TSharedPtr<SWidget> Focusable(const TSharedRef<SWidget>& Root, int32 Remaining = 32)
{
	if (--Remaining < 0 || !Root->GetVisibility().IsVisible()) return {};
	if (Root->SupportsKeyboardFocus()) return Root;
	auto* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Match = Focusable(Children->GetChildAt(Index), Remaining)) return Match;
	return {};
}
inline FUIAction MenuAction(const TSharedRef<SWidget>& Menu, const FString& Agent)
{
	const FName Tag(*(TEXT("NativeChat.NewChat.") + Agent));
	for (const auto& Block : StaticCastSharedRef<SMultiBoxWidget>(Menu)->GetMultiBox()->GetBlocks())
		if (Block->GetTutorialHighlightName() == Tag) return Block->GetDirectActions();
	return FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([] { return false; }));
}
struct FFixture : TSharedFromThis<FFixture>
{
	FNativeChatFirstUseState State;
	TArray<FACPAgentConfig> Configs;
	TSharedPtr<FNativeChatSetupIntent> Intent;
	TSharedPtr<FNativeOnboardingJourney> Journey;
	TUniquePtr<FNativeChatSettingsWindow> Settings;
	TSharedPtr<SWindow> SettingsWindow;
	TSharedPtr<SWidget> Shell, LastMenu;
	TWeakPtr<SWidget> Connections;
	TWeakPtr<SWidget> FirstUse;
	TAttribute<bool> LastMenuVisit = false;
	FNativeChatBackgroundJobs* Jobs = nullptr;
	float Width = 272.f;
	// Optional real setup widgets with owned workers; default tests remain no-I/O.
	TFunction<TSharedRef<SWidget>(const FNativeOnboardingTarget&, FNativeClientGuidance)> ConnectionBuilder;
	TFunction<void(const TSharedRef<SWidget>&)> StopConnection;
	int32 Starts = 0, Setups = 0, AppRoutes = 0, Menus = 0, Reads = 0, Manage = 0;
	int32 ConnectionSteps = 0, StoppedConnectionSteps = 0, ExternalOpens = 0, Verifications = 0, Tasks = 0;
	FString StartedAgent, Notice;
	void Initialize(FNativeChatSettingsWindow::FPresent Present = {})
	{
		const TWeakPtr<FFixture> Weak = AsShared();
		NeoStackClientReadiness::FKey Project;
		Project.Environment = NeoStackClientReadiness::EEnvironment::Windows;
		Project.CanonicalProject = TEXT("C:/OwnedFirstUseProject"); Project.ConfigurationRevision = 1;
		Journey = CreateNativeOnboardingJourney(Project);
		FACPAgentConfig Cloud; Cloud.AgentName = TEXT("NeoStack Cloud"); Cloud.RegistryId = TEXT("neostack");
		Cloud.bIsBuiltIn = true; Cloud.GatewayProviderId = TEXT("neostack"); Cloud.Status = EACPAgentStatus::Available;
		FACPAgentConfig Local; Local.AgentName = TEXT("Local & BYOK Chat"); Local.bIsBuiltIn = true; Local.Status = EACPAgentStatus::MissingApiKey;
		Configs = {Local, Cloud};
		Intent = MakeShared<FNativeChatSetupIntent>([Weak](const FString& Name, FACPAgentConfig& Out)
		{
			const auto Self = Weak.Pin(); if (!Self || Self->State.bStopped) return false;
			++Self->Reads;
			for (const auto& Config : Self->Configs) if (Config.AgentName.Equals(Name, ESearchCase::CaseSensitive)) { Out = Config; return true; }
			return false;
		}, [Weak](const FString& Name)
		{
			const auto Self = Weak.Pin(); if (!Self || Self->State.bStopped) return false;
			++Self->Starts; Self->StartedAgent = Name; Self->State.bHasSession = true; return true;
		}, FSimpleDelegate::CreateLambda([Weak]
		{
			if (const auto Self = Weak.Pin()) { ++Self->Setups; Self->Settings->Open(Self->Intent); }
		}), FSimpleDelegate(), [Weak](const FText& Text) { if (const auto Self = Weak.Pin()) Self->Notice = Text.ToString(); });
		Settings = MakeUnique<FNativeChatSettingsWindow>([Weak, Present](const TSharedRef<SWindow>& Window, bool bNew)
		{
			if (const auto Self = Weak.Pin()) Self->SettingsWindow = Window;
			if (Present) Present(Window, bNew);
		}, [Weak](TSharedPtr<FNativeChatSetupIntent> Pending) -> TSharedRef<SWidget>
		{
			const auto Self = Weak.Pin(); if (!Self) return SNullWidget::NullWidget;
			Self->Shell = BuildNativeChatSetupSettingsForTest(Pending, [Weak](FName Section) -> TSharedRef<SWidget>
			{
				const auto Owner = Weak.Pin(); if (!Owner) return SNullWidget::NullWidget;
				if (Section == TEXT("MCP"))
				{
					FNativeClientConnectionsFixture Input;
					Input.Input.Key.Environment = NeoStackClientReadiness::EEnvironment::Windows;
					Input.Input.Key.Client = NeoStackClientReadiness::EClient::Codex;
					Input.Input.Key.Surface = NeoStackClientReadiness::ESurface::Desktop;
					Input.Input.Key.CanonicalProject = TEXT("C:/OwnedFirstUseProject");
					Input.Input.Candidates.Add({Input.Input.Key.Client, Input.Input.Key.Surface,
						NeoStackClientReadiness::ECandidateSource::ExplicitPath, TEXT("C:/OwnedFirstUseFixture/Codex.exe")});
					Input.Jobs = Owner->Jobs; Input.FileExists = [](const FString&) { return true; };
					Input.OpenOfficialPage = [Weak](const FString&) { if (const auto F = Weak.Pin()) ++F->ExternalOpens; };
					// A positive owned observation is deliberately separate from unknown auth.
					const auto Panel = BuildNativeClientConnectionsForTest(MoveTemp(Input)); Owner->Connections = Panel; return Panel;
				}
				return SNew(STextBlock).Text(FText::FromName(Section));
			});
			return Self->Shell.ToSharedRef();
		});
	}
	TAttribute<bool> Current()
	{
		return TAttribute<bool>::CreateLambda([Weak = TWeakPtr<FFixture>(AsShared())]
		{ const auto Self = Weak.Pin(); return Self && ShouldShowNativeChatFirstUse(Self->State); });
	}
	TSharedRef<SWidget> Menu(TAttribute<bool> ExactVisit)
	{
		++Menus;
		LastMenuVisit = ExactVisit;
		LastMenu = BuildNativeNewChatMenu(Configs, Intent.ToSharedRef(), FSimpleDelegate::CreateLambda([Weak = TWeakPtr<FFixture>(AsShared())]
		{ if (const auto Self = Weak.Pin()) ++Self->Manage; }), MoveTemp(ExactVisit));
		return LastMenu.ToSharedRef();
	}
	TSharedRef<SWidget> Build()
	{
		const TWeakPtr<FFixture> Weak = AsShared();
		FNativeOnboardingActions Actions;
		// An engaged empty observation list prevents the production discovery path.
		Actions.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>();
		Actions.ConnectionStepForTest = [Weak](const FNativeOnboardingTarget& Target, FNativeClientGuidance Guidance) -> TSharedRef<SWidget>
		{
			if (const auto Self = Weak.Pin())
			{ ++Self->ConnectionSteps; const auto Builder = Self->ConnectionBuilder; if (Builder) return Builder(Target, MoveTemp(Guidance)); }
			return SNew(STextBlock).Text(FText::FromString(TEXT("Owned connection step")));
		};
		Actions.StopConnectionStepForTest = [Weak](const TSharedRef<SWidget>& Widget)
		{ if (const auto Self = Weak.Pin()) { ++Self->StoppedConnectionSteps; const auto Stop = Self->StopConnection; if (Stop) Stop(Widget); } };
		FNativeOnboardingVerificationIO VerificationIO;
		VerificationIO.GetService = [Weak]() -> TSharedPtr<NeoStackGuidedCheck::FService> { if (const auto Self = Weak.Pin()) ++Self->Verifications; return {}; };
		VerificationIO.Copy = [Weak](const FString&) { if (const auto Self = Weak.Pin()) ++Self->Tasks; return false; };
		VerificationIO.Open = [Weak](const FString&) { if (const auto Self = Weak.Pin()) ++Self->ExternalOpens; return false; };
		Actions.VerificationForTest = MoveTemp(VerificationIO);
		const auto Result = BuildNativeChatFirstUse(Current(), TAttribute<float>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self ? Self->Width : 272.f; }),
			[Weak](TAttribute<bool> ExactVisit) -> TSharedRef<SWidget>
			{ const auto Self = Weak.Pin(); return Self ? Self->Menu(MoveTemp(ExactVisit)) : SNullWidget::NullWidget; },
			FSimpleDelegate::CreateLambda([Weak] { if (const auto Self = Weak.Pin()) { ++Self->AppRoutes; Self->Settings->OpenSection("MCP"); } }),
			Journey, MoveTemp(Actions));
		FirstUse = Result; return Result;
	}
	void CloseSettings()
	{
		if (const auto Panel = Connections.Pin()) ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef());
		if (Settings) Settings->Close();
		Connections.Reset(); Shell.Reset(); SettingsWindow.Reset();
	}
	void Stop()
	{
		State.bStopped = true;
		if (const auto Front = FirstUse.Pin()) ShutdownNativeChatFirstUse(Front.ToSharedRef());
		CloseSettings(); LastMenu.Reset();
	}
	~FFixture() { Stop(); }
};
}
#endif
