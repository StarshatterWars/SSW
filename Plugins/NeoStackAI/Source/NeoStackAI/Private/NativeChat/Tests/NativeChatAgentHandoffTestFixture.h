// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatSetupIntent.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatAgentSetupSettings.h"
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/Paths.h"

namespace NeoStackNativeChat
{
inline TSharedPtr<SWidget> AgentHandoffControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	for (int32 I = 0; I < Root->GetChildren()->Num(); ++I)
		if (auto Found = AgentHandoffControl(Root->GetChildren()->GetChildAt(I), Tag)) return Found;
	return {};
}
inline void ClickAgentHandoff(const TSharedRef<SWidget>& Root, FName Tag)
{ if (auto Button = AgentHandoffControl(Root, Tag)) StaticCastSharedPtr<SButton>(Button)->SimulateClick(); }

struct FAgentHandoffFixture
{
	TMap<FString, FACPAgentConfig> Configs;
	TArray<FNativeAgentSetupSnapshot> Rows;
	TSharedPtr<FNativeChatSetupIntent> Intent;
	TSharedPtr<SWidget> Shell, Page, Auth;
	TArray<TSharedRef<SWidget>> OwnedPages;
	TSharedPtr<SEditableTextBox> Draft;
	TArray<FString> Starts, AuthProviders, AuthMethods;
	int32 AuthBuilds = 0, Cancellations = 0;
	bool bCancelDuringAuthBuild = false;
	FAgentHandoffFixture()
	{
		FACPAgentConfig Managed; Managed.AgentName = TEXT("Chosen Claude"); Managed.RegistryId = TEXT("claude-acp");
		Managed.Status = EACPAgentStatus::Unknown; Managed.StatusMessage = TEXT("Configured agent; runtime availability has not been confirmed.");
		FACPAgentConfig Custom; Custom.AgentName = TEXT("Local custom adapter"); Custom.ExecutablePath = TEXT("fictional-command");
		Custom.Status = EACPAgentStatus::Unknown; Custom.StatusMessage = TEXT("Custom executable has not been confirmed.");
		Configs.Add(Managed.AgentName, Managed); Configs.Add(Custom.AgentName, Custom);
		FNativeAgentSetupSnapshot Cloud; Cloud.Id = TEXT("builtin:cloud"); Cloud.Name = TEXT("Other Cloud"); Cloud.Family = ENativeAgentSetupFamily::Cloud;
		FNativeAgentSetupSnapshot Registry; Registry.Id = TEXT("registry:claude-acp"); Registry.RegistryId = TEXT("claude-acp");
		Registry.Name = TEXT("Catalog Claude label"); Registry.AuthProviderId = TEXT("claude-code"); Registry.bEnabled = true;
		Registry.bCatalogKnown = false; Registry.Distribution = FText::FromString(TEXT("Managed built-in adapter"));
		FNativeAgentSetupSnapshot Local; Local.Id = TEXT("custom:3:Local custom adapter"); Local.AgentName = Custom.AgentName;
		Local.Name = Custom.AgentName; Local.bEnabled = true; Local.Family = ENativeAgentSetupFamily::CustomExecutable; Local.AuthProviderId = TEXT("local-custom-adapter");
		Rows = {Cloud, Registry, Local};
		Draft = SNew(SEditableTextBox).Text(FText::FromString(TEXT("unfinished chat prompt")));
		Intent = MakeShared<FNativeChatSetupIntent>(
			[this](const FString& Name, FACPAgentConfig& Out) { if (const auto* Config = Configs.Find(Name)) { Out = *Config; return true; } return false; },
			[this](const FString& Name) { Starts.Add(Name); return true; },
			FSimpleDelegate::CreateLambda([this] { Open(); }),
			FSimpleDelegate::CreateLambda([this] { ++Cancellations; }), [](const FText&) {});
	}
	~FAgentHandoffFixture()
	{
		for (const auto& Owned : OwnedPages) ShutdownNativeAgentSetupForTest(Owned);
		Shell.Reset(); Page.Reset(); Auth.Reset(); OwnedPages.Empty(); Intent.Reset();
	}
	void Open()
	{
		if (Shell) { RouteNativeChatSettingsSetup(Shell.ToSharedRef(), Intent.ToSharedRef()); return; }
		Shell = BuildNativeChatSetupSettingsForTest(Intent,
			[](FName Section) -> TSharedRef<SWidget> { return SNew(STextBlock).Text(FText::FromName(Section)); },
			[this](const FNativeAgentSetupTarget& Target, TFunction<bool()> IsCurrent)
			{
				Page = BuildNativeAgentSetupSettingsForTest(Rows, Target, MoveTemp(IsCurrent),
					[this](const FString& Provider, TFunction<bool()> Admit)
					{
						++AuthBuilds; if (bCancelDuringAuthBuild) Intent->Cancel();
						NeoStackNativeAgentAuth::FContext Context;
						Context.ProjectDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
						Context.ProviderId = Provider; Context.ConfigurationRevision = TEXT("fixture");
						NeoStackNativeAgentAuth::FTransport Transport;
						Transport.GetConnection = [Project = Context.ProjectDirectory]
						{ NeoStackNativeAgentAuth::FConnection Value; Value.Identity = TEXT("fixture-host"); Value.ProjectDirectory = Project; Value.bReady = true; Value.bSupportsAuthSelection = true; return Value; };
						Transport.SendRequest = [this](const NeoStackNativeAgentAuth::FConnection&, const FString& Method,
							const TSharedPtr<FJsonObject>& Params, NeoStackNativeAgentAuth::FTransport::FCallback)
						{
							FString ProviderId; Params->TryGetStringField(TEXT("agentId"), ProviderId);
							AuthProviders.Add(ProviderId); AuthMethods.Add(Method); return false;
						};
						Auth = BuildNativeAgentAuthSettings(Context, NeoStackNativeAgentAuth::FOperation::CreateForTransport(Context, MoveTemp(Transport)), MoveTemp(Admit));
						return Auth.ToSharedRef();
					});
				OwnedPages.Add(Page.ToSharedRef()); return Page.ToSharedRef();
			});
	}
	FUIAction Action(const FString& Agent)
	{
		TArray<FACPAgentConfig> Values; Configs.GenerateValueArray(Values);
		const auto Menu = BuildNativeNewChatMenu(MoveTemp(Values), Intent.ToSharedRef(), FSimpleDelegate());
		const auto Box = StaticCastSharedRef<SMultiBoxWidget>(Menu)->GetMultiBox();
		const FName Tag(*(TEXT("NativeChat.NewChat.") + Agent));
		for (const auto& Block : Box->GetBlocks()) if (Block->GetTutorialHighlightName() == Tag) return Block->GetDirectActions();
		return FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([] { return false; }));
	}
};
}
#endif
