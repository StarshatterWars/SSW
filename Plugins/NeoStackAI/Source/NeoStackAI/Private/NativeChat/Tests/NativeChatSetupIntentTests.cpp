// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatSetupIntent.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "ImageUtils.h"
#include "RHI.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "UObject/StrongObjectPtr.h"

namespace SetupIntentTestsPrivate
{
TSharedPtr<SWidget> FindSetupWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 I=0; I<Children->Num(); ++I) if (auto Found = FindSetupWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
struct FSetupFixture
{
	TMap<FString,FACPAgentConfig> Configs;
	TSharedPtr<NeoStackNativeChat::FNativeChatSetupIntent> Intent;
	TUniquePtr<NeoStackNativeChat::FNativeChatSettingsWindow> Host;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> Shell;
	TSharedPtr<SEditableTextBox> ProviderDraft;
	TArray<FString> Starts;
	FString Notice, CurrentChat = TEXT("existing-chat"), ComposerDraft = TEXT("unfinished prompt");
	int32 NewWindows = 0, Presentations = 0, ProviderPages = 0, Cancellations = 0;
	bool bStartSucceeds = true, bReenterOnStart = false;
	FSetupFixture()
	{
		using namespace NeoStackNativeChat;
		FACPAgentConfig Cloud; Cloud.AgentName=TEXT("NeoStack Cloud"); Cloud.bIsBuiltIn=true;
		Cloud.RegistryId=TEXT("neostack"); Cloud.GatewayProviderId=TEXT("neostack"); Cloud.Status=EACPAgentStatus::MissingApiKey;
		FACPAgentConfig Local; Local.AgentName=TEXT("Local & BYOK Chat"); Local.bIsBuiltIn=true; Local.Status=EACPAgentStatus::MissingApiKey;
		Configs.Add(Cloud.AgentName,Cloud); Configs.Add(Local.AgentName,Local);
		Intent=MakeShared<FNativeChatSetupIntent>(
			[this](const FString& Name,FACPAgentConfig& Out) { if (const auto* Found=Configs.Find(Name)) { Out=*Found; return true; } return false; },
			[this](const FString& Name)
			{
				Starts.Add(Name);
				if (bReenterOnStart) { Intent->ChooseAgent(TEXT("Local & BYOK Chat")); return true; }
				if (bStartSucceeds) { CurrentChat=Name; if (Host->IsSetup()) Host->Close(); }
				return bStartSucceeds;
			},
			FSimpleDelegate::CreateLambda([this] { Host->Open(Intent); }),
			FSimpleDelegate::CreateLambda([this] { ++Cancellations; Host->Close(); }),
			[this](const FText& Text) { Notice=Text.ToString(); });
		Host=MakeUnique<FNativeChatSettingsWindow>(
			[this](const TSharedRef<SWindow>& NewWindow,bool bNew) { Window=NewWindow; ++Presentations; if (bNew) ++NewWindows; },
			[this](TSharedPtr<FNativeChatSetupIntent> Pending)
			{
				const auto Built=BuildNativeChatSetupSettingsForTest(Pending,[this](FName Section)->TSharedRef<SWidget>
				{
					// Only section content is substituted. Real shell routing/banner/menu/window
					// ownership execute, without account initialization or provider requests.
					if (Section==TEXT("Providers"))
					{
						++ProviderPages;
						return SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("Chat providers")))]
						+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(ProviderDraft,SEditableTextBox).HintText(FText::FromString(TEXT("Provider draft fixture")))];
					}
					return SNew(STextBlock).Text(FText::FromString(Section==TEXT("Account") ? TEXT("Account & usage") : Section.ToString()));
				});
				Shell=Built; return Built;
			});
	}
	~FSetupFixture() { Host->Close(); ProviderDraft.Reset(); Window.Reset(); Host.Reset(); Intent.Reset(); }
	TSharedRef<SWidget> Menu()
	{
		using namespace NeoStackNativeChat;
		TArray<FACPAgentConfig> Rows; Configs.GenerateValueArray(Rows);
		return BuildNativeNewChatMenu(MoveTemp(Rows),Intent.ToSharedRef(),FSimpleDelegate::CreateLambda([this] { Host->Open(); }));
	}
	FUIAction MenuAction(const TSharedRef<SWidget>& MenuWidget,const FString& Name)
	{
		const auto Multi=StaticCastSharedRef<SMultiBoxWidget>(MenuWidget)->GetMultiBox();
		const FName Tag(*(TEXT("NativeChat.NewChat.")+Name));
		for (const auto& Block:Multi->GetBlocks()) if (Block->GetTutorialHighlightName()==Tag) return Block->GetDirectActions();
		return FUIAction(FExecuteAction(),FCanExecuteAction::CreateLambda([] { return false; }));
	}
	TSharedPtr<SButton> StartButton()
	{
		const auto Content=Shell.Pin(); if (!Content) return nullptr;
		return StaticCastSharedPtr<SButton>(FindSetupWidget(Content.ToSharedRef(),TEXT("NativeSetup.Start")));
	}
	void Ready(const FString& Name,bool bReady,bool bNotify=true)
	{
		Configs.FindChecked(Name).Status=bReady ? EACPAgentStatus::Available : EACPAgentStatus::MissingApiKey;
		if (bNotify) Intent->OnChanged.Broadcast();
	}
};
} // namespace SetupIntentTestsPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSetupIntentTest,"NeoStack.NativeChat.Settings.NewChatSetup",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FNativeChatSetupIntentTest::RunTest(const FString&)
{
	using namespace SetupIntentTestsPrivate;
	using namespace NeoStackNativeChat;
	if (!TestTrue(TEXT("Slate initialized"),FSlateApplication::IsInitialized())) return false;
	{
		FSetupFixture Ordinary; Ordinary.Host->Open();
		SelectNativeChatSettingsSectionForTest(Ordinary.Shell.Pin().ToSharedRef(),TEXT("Providers"));
		Ordinary.ProviderDraft->SetText(FText::FromString(TEXT("ordinary unsaved provider draft")));
		const auto Window=Ordinary.Window; const auto Shell=Ordinary.Shell.Pin();
		Ordinary.Ready(TEXT("NeoStack Cloud"),true);
		Ordinary.MenuAction(Ordinary.Menu(),TEXT("NeoStack Cloud")).Execute();
		TestTrue(TEXT("Ordinary ready-agent start leaves unrelated settings open"),Ordinary.Window==Window && Ordinary.Shell.Pin()==Shell && !Ordinary.Host->IsSetup());
		TestEqual(TEXT("Ordinary start preserves unsaved provider draft"),Ordinary.ProviderDraft->GetText().ToString(),FString(TEXT("ordinary unsaved provider draft")));
	}
	FSetupFixture F;
	F.Host->Open(); const auto ExistingWindow=F.Window;
	TestTrue(TEXT("Generic settings shell can be on another page"),SelectNativeChatSettingsSectionForTest(F.Shell.Pin().ToSharedRef(),TEXT("Preferences")));
	const auto Menu=F.Menu();
	const auto Cloud=F.MenuAction(Menu,TEXT("NeoStack Cloud")), Local=F.MenuAction(Menu,TEXT("Local & BYOK Chat"));
	TestTrue(TEXT("Unavailable builtins have executable setup menu entries"),Cloud.CanExecute() && Local.CanExecute());
	Cloud.Execute();
	TestEqual(TEXT("Cloud routes the existing real settings shell to Account"),NativeChatSettingsSectionForTest(F.Shell.Pin().ToSharedRef()),FName(TEXT("Account")));
	TestTrue(TEXT("Existing window is reused"),F.Window==ExistingWindow && F.NewWindows==1);
	TestFalse(TEXT("Cloud copy does not ask for an API key"),F.Intent->GetView().Detail.ToString().Contains(TEXT("key")));
	TestEqual(TEXT("Setup entry does not create a session"),F.Starts.Num(),0);
	TestEqual(TEXT("Setup preserves current chat"),F.CurrentChat,FString(TEXT("existing-chat")));
	TestEqual(TEXT("Setup preserves composer draft"),F.ComposerDraft,FString(TEXT("unfinished prompt")));
	Local.Execute();
	TestEqual(TEXT("BYOK routes to Chat providers"),NativeChatSettingsSectionForTest(F.Shell.Pin().ToSharedRef()),FName(TEXT("Providers")));
	TestTrue(TEXT("BYOK copy includes local providers"),F.Intent->GetView().Detail.ToString().Contains(TEXT("local provider")));
	F.ProviderDraft->SetText(FText::FromString(TEXT("unfinished provider endpoint")));
	const auto Draft=F.ProviderDraft; const int32 PageCount=F.ProviderPages;
	Local.Execute();
	TestTrue(TEXT("Same-section route retains the actual provider editor"),F.ProviderDraft==Draft && F.ProviderPages==PageCount);
	TestEqual(TEXT("Same-section route retains unsaved text"),F.ProviderDraft->GetText().ToString(),FString(TEXT("unfinished provider endpoint")));
	F.Ready(TEXT("NeoStack Cloud"),true);
	TestEqual(TEXT("Another agent becoming ready cannot replace setup target"),F.Intent->GetView().AgentName,FString(TEXT("Local & BYOK Chat")));
	F.Ready(TEXT("Local & BYOK Chat"),true);
	TestTrue(TEXT("Committed readiness enables Start"),F.StartButton()->IsEnabled());
	TestEqual(TEXT("Readiness updates never auto-create a chat"),F.Starts.Num(),0);
	F.Ready(TEXT("Local & BYOK Chat"),false,false);
	F.StartButton()->SimulateClick();
	TestEqual(TEXT("Enabled-looking stale button rechecks current readiness"),F.Starts.Num(),0);
	TestTrue(TEXT("Rejected start retains its exact setup target"),F.Intent->HasTarget());
	F.Ready(TEXT("Local & BYOK Chat"),true);
	TWeakPtr<SWidget> OldShell=F.Shell;
	F.StartButton()->SimulateClick();
	TestTrue(TEXT("Explicit Start creates exactly the chosen agent"),F.Starts.Num()==1 && F.Starts[0]==TEXT("Local & BYOK Chat"));
	TestFalse(TEXT("Successful start clears intent"),F.Intent->HasTarget());
	TestFalse(TEXT("Closing settings inside Start releases shell safely"),OldShell.IsValid());
	TestEqual(TEXT("Starting chat leaves prior prompt text untouched"),F.ComposerDraft,FString(TEXT("unfinished prompt")));

	// A menu built before status arrived must resolve the current source when activated.
	Cloud.Execute();
	TestTrue(TEXT("Menu click rechecks availability and starts directly when already ready"),F.Starts.Num()==2 && F.Starts.Last()==TEXT("NeoStack Cloud"));
	F.Ready(TEXT("NeoStack Cloud"),false); Cloud.Execute();
	F.Configs.FindChecked(TEXT("NeoStack Cloud")).RegistryId=TEXT("replacement");
	F.Ready(TEXT("NeoStack Cloud"),true);
	TestFalse(TEXT("Same display name with changed identity cannot satisfy saved target"),F.Intent->Start());
	TestEqual(TEXT("Identity mismatch never creates another session"),F.Starts.Num(),2);
	F.Configs.FindChecked(TEXT("NeoStack Cloud")).RegistryId=TEXT("neostack");
	F.Ready(TEXT("NeoStack Cloud"),false); Cloud.Execute();
	F.Ready(TEXT("NeoStack Cloud"),true); F.Ready(TEXT("Local & BYOK Chat"),false);
	F.bReenterOnStart=true; F.Intent->Start(); F.bReenterOnStart=false;
	TestEqual(TEXT("Reentrant newer choice survives completion of the old target"),F.Intent->GetView().AgentName,FString(TEXT("Local & BYOK Chat")));
	F.Ready(TEXT("Local & BYOK Chat"),true); F.bStartSucceeds=false;
	TestFalse(TEXT("Failed creation does not complete setup"),F.Intent->Start());
	TestTrue(TEXT("Failed creation retains target and actionable error"),F.Intent->HasTarget() && !F.Intent->GetView().Error.IsEmpty());
	const auto Cancel=StaticCastSharedPtr<SButton>(SetupIntentTestsPrivate::FindSetupWidget(F.Shell.Pin().ToSharedRef(),TEXT("NativeSetup.Cancel")));
	Cancel->SimulateClick(); TestFalse(TEXT("Explicit cancel clears target"),F.Intent->HasTarget());
	TestEqual(TEXT("Cancel owns exactly one close callback"),F.Cancellations,1);

	// Same ordering as the actual Cloud cache updater: registered before the banner.
	FSimpleMulticastDelegate AuthSignal;
	F.Ready(TEXT("NeoStack Cloud"),false); Cloud.Execute();
	bool SignedIn=true;
	AuthSignal.AddLambda([&] { F.Ready(TEXT("NeoStack Cloud"),SignedIn,false); });
	TSharedPtr<SWidget> Banner=BuildNativeChatSetupAuthBannerForTest(F.Intent.ToSharedRef(),AuthSignal);
	const auto AuthStart=StaticCastSharedPtr<SButton>(SetupIntentTestsPrivate::FindSetupWidget(Banner.ToSharedRef(),TEXT("NativeSetup.Start")));
	AuthSignal.Broadcast();
	TestFalse(TEXT("Banner does not publish stale readiness from inside auth broadcast"),AuthStart->IsEnabled());
	FlushNativeChatSetupAuthForTest(Banner.ToSharedRef());
	TestTrue(TEXT("Deferred auth callback reads updated Cloud cache"),AuthStart->IsEnabled());
	SignedIn=false; AuthSignal.Broadcast(); FlushNativeChatSetupAuthForTest(Banner.ToSharedRef());
	TestFalse(TEXT("Deferred auth callback also handles sign-out"),AuthStart->IsEnabled());
	AuthSignal.Broadcast(); Banner.Reset(); // Closing with a queued auth callback must detach it.
	AuthSignal.Clear();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSetupIntentRenderingTest,"NeoStack.NativeChat.NewChatSetup.Rendering",
	EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatSetupIntentRenderingTest::RunTest(const FString&)
{
	using namespace SetupIntentTestsPrivate;
	using namespace NeoStackNativeChat;
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Real Slate renderer is available"),FSlateApplication::IsInitialized() && GDynamicRHI!=nullptr)) return false;
	if (FParse::Param(FCommandLine::Get(),TEXT("NSRequireAMDRendering")) && !TestEqual(TEXT("Required AMD renderer"),GRHIVendorId,uint32(0x1002))) return false;
	const FString Output=FPaths::ProjectSavedDir()/TEXT("Automation/NativeChatSetupIntentRendering"); IFileManager::Get().MakeDirectory(*Output,true);
	FWidgetRenderer Renderer(true,false); int32 Captures=0;
	struct FCase { const TCHAR* Name; const TCHAR* Agent; bool Ready; int32 Width; float Scale; };
	const FCase Cases[]={{TEXT("cloud-setup-640-100"),TEXT("NeoStack Cloud"),false,640,1},
		{TEXT("byok-setup-640-125"),TEXT("Local & BYOK Chat"),false,640,1.25f},
		{TEXT("cloud-ready-800-125"),TEXT("NeoStack Cloud"),true,800,1.25f},
		{TEXT("byok-ready-640-100"),TEXT("Local & BYOK Chat"),true,640,1}};
	auto Capture=[&](const TSharedRef<SWidget>& Root,const FString& Name,int32 Width,int32 Height,float Scale)
	{
		const FVector2D Pixels(Width*Scale,Height*Scale);
		TStrongObjectPtr<UTextureRenderTarget2D> Target(FWidgetRenderer::CreateTargetFor(Pixels,TF_Bilinear,true));
		if (!TestTrue(TEXT("Capture target created"),Target.IsValid())) return;
		for (int32 Pass=0;Pass<4;++Pass)
		{
			Root->SlatePrepass(Scale); Renderer.DrawWidget(Target.Get(),Root,Scale,Pixels,0.016f); FlushRenderingCommands();
			const auto SlateRenderer=FSlateApplication::Get().GetRenderer();
			FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
		}
		TArray<FColor> Bitmap;
		if (TestTrue(TEXT("Capture pixels read"),Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap)))
		{
			TArray64<uint8> Png; FImageUtils::PNGCompressImageArray(int32(Pixels.X),int32(Pixels.Y),MakeArrayView(Bitmap),Png);
			if (TestTrue(TEXT("Capture saved"),FFileHelper::SaveArrayToFile(Png,*(Output/(Name+TEXT(".png")))))) ++Captures;
		}
	};
	for (const auto& Case:Cases)
	{
		FSetupFixture F; F.Intent->ChooseAgent(Case.Agent); F.Ready(Case.Agent,Case.Ready);
		const auto Root=F.Shell.Pin().ToSharedRef(); Capture(Root,Case.Name,Case.Width,480,Case.Scale);
		for (FName Tag:{FName(TEXT("NativeSetup.Title")),FName(TEXT("NativeSetup.Detail")),FName(TEXT("NativeSetup.Start")),FName(TEXT("NativeSetup.Cancel"))})
		{
			const auto Control=SetupIntentTestsPrivate::FindSetupWidget(Root,Tag); if (!TestTrue(TEXT("Banner control exists"),Control.IsValid())) continue;
			const auto& G=Control->GetCachedGeometry(); const FVector2D P=Root->GetCachedGeometry().AbsoluteToLocal(G.GetAbsolutePosition());
			TestTrue(TEXT("Banner control remains inside settings width"),P.X>=0 && P.X+G.GetLocalSize().X<=Case.Width+1);
		}
		TestEqual(TEXT("Rendering cannot create a chat"),F.Starts.Num(),0);
	}
	{
		FSetupFixture F; const auto Menu=SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(8)[F.Menu()];
		Capture(Menu,TEXT("menu-setup-320-125"),320,260,1.25f);
	}
	{
		// A real native close dispatches OnWindowClosed before renderer/native teardown.
		// Cancelling setup from that notification must not request a second destruction.
		FSetupFixture F; F.Intent->ChooseAgent(TEXT("NeoStack Cloud"));
		const auto Window=F.Window.ToSharedRef(); FSlateApplication::Get().AddWindow(Window,false);
		int32 Closed=0; Window->GetOnWindowClosedEvent().AddLambda([&Closed](const TSharedRef<SWindow>&) { ++Closed; });
		const auto OtherContent=SNew(SBorder);
		const auto OtherWindow=SNew(SWindow).ClientSize(FVector2D(200,100))[OtherContent];
		FSlateApplication::Get().AddWindow(OtherWindow,false);
		int32 OtherClosed=0; OtherWindow->GetOnWindowClosedEvent().AddLambda([&OtherClosed](const TSharedRef<SWindow>&) { ++OtherClosed; });
		TestFalse(TEXT("Account handoff cannot close unrelated containing windows"),FNativeChatSettingsWindow::CloseOwningWindow(OtherContent));
		TestEqual(TEXT("Unrelated window remains open"),OtherClosed,0);
		TestTrue(TEXT("Accepted handoff closes only exact owning settings"),FNativeChatSettingsWindow::CloseOwningWindow(Window->GetContent()));
		TestFalse(TEXT("Repeated handoff cannot re-close retired settings"),FNativeChatSettingsWindow::CloseOwningWindow(Window->GetContent()));
		OtherWindow->RequestDestroyWindow();
		TestEqual(TEXT("Native close destroys settings exactly once"),Closed,1);
		TestFalse(TEXT("Native close clears setup target"),F.Intent->HasTarget());
		TestFalse(TEXT("Native close forgets helper ownership before cancel callback"),F.Host->IsSetup());
		TestEqual(TEXT("Native close cancels once"),F.Cancellations,1);
	}
	FlushRenderingCommands(); TestEqual(TEXT("Focused setup/menu captures"),Captures,5); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeManagedAccountResolution, "NeoStack.NativeChat.Settings.ManagedAccountResolution",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeManagedAccountResolution::RunTest(const FString&)
{
	using namespace SetupIntentTestsPrivate;
 using namespace NeoStackNativeChat;
 FACPAgentConfig Managed; Managed.RegistryId=TEXT("codex-acp"); Managed.AgentName=TEXT("Catalog name"); Managed.Status=EACPAgentStatus::Available;
 const TArray<FString> Enabled{TEXT("codex-acp")};
 TestEqual(TEXT("Enabled exact identity resolves independently of label"), ResolveNativeManagedAccountAgent(TEXT("codex-acp"),{Managed},Enabled),Managed.AgentName);
 TestTrue(TEXT("Disabled entry cannot start"), ResolveNativeManagedAccountAgent(TEXT("codex-acp"),{Managed},{}).IsEmpty());
 auto Custom=Managed; Custom.RegistryId.Reset(); Custom.AgentName=TEXT("Codex");
 TestTrue(TEXT("Display name cannot authorize managed installation"),ResolveNativeManagedAccountAgent(TEXT("codex-acp"),{Custom},Enabled).IsEmpty());
 Managed.ExecutablePath=TEXT("C:/obsolete/codex.exe");
 TestTrue(TEXT("Obsolete custom executable cannot bypass managed installer"),ResolveNativeManagedAccountAgent(TEXT("codex-acp"),{Managed},Enabled).IsEmpty());
 Managed.ExecutablePath.Reset();
 TestTrue(TEXT("Duplicate identities are refused"),ResolveNativeManagedAccountAgent(TEXT("codex-acp"),{Managed,Managed},Enabled).IsEmpty());
 TestTrue(TEXT("Unsupported catalog identity is refused"),ResolveNativeManagedAccountAgent(TEXT("other"),{Managed},{TEXT("other")}).IsEmpty());
 return true;
}
#endif
