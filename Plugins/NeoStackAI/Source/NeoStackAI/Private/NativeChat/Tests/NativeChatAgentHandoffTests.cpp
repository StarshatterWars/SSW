// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatAgentHandoffTestFixture.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatStyle.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Widgets/Layout/SBorder.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentHandoffIdentityTest, "NeoStack.NativeChat.Settings.AgentSetupIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentHandoffIdentityTest::RunTest(const FString&)
{
	FACPAgentConfig Config; Config.AgentName = TEXT("Exact name"); Config.RegistryId = TEXT("chosen-id");
	TestEqual(TEXT("Unavailable external agent has a diagnostics route"), FNativeChatSetupIntent::SetupSection(Config), FName(TEXT("Agents")));
	Config.GatewayProviderId = TEXT("other-gateway");
	TestTrue(TEXT("Unrelated gateway is not treated as an external adapter"), FNativeChatSetupIntent::SetupSection(Config).IsNone());
	FAgentHandoffFixture F;
	const FNativeAgentSetupTarget Registry{TEXT("Chosen Claude"), TEXT("claude-acp")};
	TestEqual(TEXT("Exact registry ID wins over catalog display name"), FindNativeAgentSetupTarget(Registry, F.Rows), 1);
	const auto DuplicateRegistry = F.Rows[1]; F.Rows.Add(DuplicateRegistry);
	TestEqual(TEXT("Duplicate registry identity refuses an ambiguous handoff"), FindNativeAgentSetupTarget(Registry, F.Rows), INDEX_NONE);
	F.Rows.Pop();
	const FString Prefix = FString::ChrN(180, TEXT('x'));
	F.Rows[2].AgentName = Prefix + TEXT("A"); F.Rows[2].Name = Prefix.Left(160);
	TestEqual(TEXT("Full custom name is independent of its truncated display label"),
		FindNativeAgentSetupTarget({Prefix + TEXT("A"), {}}, F.Rows), 2);
	TestEqual(TEXT("Same visible prefix cannot select another custom agent"),
		FindNativeAgentSetupTarget({Prefix + TEXT("B"), {}}, F.Rows), INDEX_NONE);
	TestEqual(TEXT("Custom identity matching remains case sensitive"),
		FindNativeAgentSetupTarget({Prefix + TEXT("a"), {}}, F.Rows), INDEX_NONE);
	const auto DuplicateCustom = F.Rows[2]; F.Rows.Add(DuplicateCustom); F.Rows.Last().Id = TEXT("different-saved-index");
	TestEqual(TEXT("Duplicate custom names cannot select the first row"), FindNativeAgentSetupTarget({Prefix + TEXT("A"), {}}, F.Rows), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentHandoffInteractionTest, "NeoStack.NativeChat.Settings.AgentSetupHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentHandoffInteractionTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FAgentHandoffFixture F;
	const auto Managed = F.Action(TEXT("Chosen Claude"));
	TestTrue(TEXT("Unavailable managed agent menu action is actionable"), Managed.CanExecute());
	Managed.Execute();
	TestEqual(TEXT("Real shell routes the selected managed agent to Agents"), NativeChatSettingsSectionForTest(F.Shell.ToSharedRef()), FName(TEXT("Agents")));
	TestEqual(TEXT("Actual diagnostics selects the exact stable registry row"), NativeAgentSetupSelectedIdForTest(F.Page.ToSharedRef()), FString(TEXT("registry:claude-acp")));
	TestTrue(TEXT("Setup shows current recorded status without claiming login failure"), F.Intent->GetView().Detail.ToString().Contains(TEXT("runtime availability")));
	TestTrue(TEXT("Selecting diagnostics does not start chat, probe files or read sign-in metadata"), F.Starts.IsEmpty() && F.AuthBuilds == 0
		&& F.AuthProviders.IsEmpty() && !NativeAgentSetupPendingForTest(F.Page.ToSharedRef()));
	const auto Shell = F.Shell;
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestTrue(TEXT("Explicit sign-in button constructs existing metadata UI once"), F.AuthBuilds == 1 && F.AuthProviders.Num() == 1
		&& F.AuthProviders[0] == TEXT("claude-code") && F.AuthMethods[0] == TEXT("runtime.auth_status"));
	const auto OldPage = F.Page, OldAuth = F.Auth;
	F.Action(TEXT("Local custom adapter")).Execute();
	TestTrue(TEXT("Changing choice reuses settings shell and exact custom identity"), F.Shell == Shell
		&& NativeAgentSetupSelectedIdForTest(F.Page.ToSharedRef()) == TEXT("custom:3:Local custom adapter"));
	ClickAgentHandoff(OldAuth.ToSharedRef(), TEXT("NativeAuth.Refresh"));
	TestEqual(TEXT("Retained prior-agent auth refresh cannot dispatch"), F.AuthProviders.Num(), 1);
	TestEqual(TEXT("Switching targets keeps sign-in metadata deferred"), F.AuthBuilds, 1);
	auto Conflicting = F.Rows; Conflicting.Add(F.Rows[2]); Conflicting.Last().Id = TEXT("custom:4:Other");
	Conflicting.Last().AgentName = TEXT("Other custom name"); Conflicting.Last().Name = TEXT("Other custom name");
	SetNativeAgentSetupSnapshotsForTest(F.Page.ToSharedRef(), Conflicting);
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestEqual(TEXT("Runtime-ID collision refuses auth even when display-name selection is exact"), F.AuthBuilds, 1);
	SetNativeAgentSetupSnapshotsForTest(F.Page.ToSharedRef(), F.Rows);
	TestEqual(TEXT("Setup preserves the actual chat draft widget text"), F.Draft->GetText().ToString(), FString(TEXT("unfinished chat prompt")));
	F.Configs.FindChecked(TEXT("Local custom adapter")).RegistryId = TEXT("replacement");
	F.Configs.FindChecked(TEXT("Local custom adapter")).Status = EACPAgentStatus::Available;
	F.Intent->OnChanged.Broadcast();
	ClickAgentHandoff(F.Shell.ToSharedRef(), TEXT("NativeSetup.Start"));
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestTrue(TEXT("Changed identity cannot start or read sign-in options for the old choice"), F.Starts.IsEmpty() && F.AuthBuilds == 1);
	TestTrue(TEXT("Rejected target does not fall back to another diagnostics row"), NativeAgentSetupSelectedIdForTest(F.Page.ToSharedRef()).IsEmpty());
	F.Configs.FindChecked(TEXT("Local custom adapter")).RegistryId.Reset();
	F.Configs.FindChecked(TEXT("Local custom adapter")).Status = EACPAgentStatus::Unknown;
	F.Action(TEXT("Local custom adapter")).Execute();
	TArray<FNativeAgentSetupSnapshot> Missing = F.Rows; Missing.RemoveAt(2);
	SetNativeAgentSetupSnapshotsForTest(F.Page.ToSharedRef(), Missing);
	TestTrue(TEXT("Removed exact row stays unavailable rather than selecting the first builtin"), NativeAgentSetupSelectedIdForTest(F.Page.ToSharedRef()).IsEmpty());
	F.Action(TEXT("Chosen Claude")).Execute();
	auto Unsupported = F.Rows; Unsupported[1].bSupported = false;
	SetNativeAgentSetupSnapshotsForTest(F.Page.ToSharedRef(), Unsupported);
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestEqual(TEXT("Unsupported distribution never reads sign-in metadata"), F.AuthBuilds, 1);
	SetNativeAgentSetupSnapshotsForTest(F.Page.ToSharedRef(), F.Rows);
	F.Configs.FindChecked(TEXT("Chosen Claude")).Status = EACPAgentStatus::Available;
	F.Intent->OnChanged.Broadcast();
	TestEqual(TEXT("Readiness notification never starts automatically"), F.Starts.Num(), 0);
	ClickAgentHandoff(F.Shell.ToSharedRef(), TEXT("NativeSetup.Start"));
	TestTrue(TEXT("Explicit Start uses the chosen manager identity only"), F.Starts.Num() == 1 && F.Starts[0] == TEXT("Chosen Claude"));
	ClickAgentHandoff(OldPage.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestEqual(TEXT("Completed intent rejects held setup actions"), F.AuthBuilds, 1);
	F.Configs.FindChecked(TEXT("Chosen Claude")).Status = EACPAgentStatus::Unknown; F.Action(TEXT("Chosen Claude")).Execute();
	F.Intent->Cancel();
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestTrue(TEXT("Cancellation preserves draft and prevents retained auth actions"), F.Cancellations == 1 && F.AuthBuilds == 1
		&& F.Draft->GetText().ToString() == TEXT("unfinished chat prompt"));
	F.Action(TEXT("Chosen Claude")).Execute(); F.bCancelDuringAuthBuild = true;
	const int32 BeforeReentrant = F.AuthProviders.Num();
	ClickAgentHandoff(F.Page.ToSharedRef(), TEXT("NativeSettings.AgentSetup.OpenAuth"));
	TestTrue(TEXT("Cancellation during auth widget construction prevents request and retires returned widget"),
		F.AuthProviders.Num() == BeforeReentrant && F.Auth && !F.Auth->IsEnabled() && !F.Intent->HasTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentHandoffRenderingTest, "NeoStack.NativeChat.Settings.AgentSetupHandoffRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAgentHandoffRenderingTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	FAgentHandoffFixture F; FWidgetRenderer Renderer(false, false);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeAgentHandoffRendering");
	IFileManager::Get().MakeDirectory(*Output, true);
	int32 Captures = 0;
	for (const TCHAR* Name : {TEXT("Chosen Claude"), TEXT("Local custom adapter")})
	{
		F.Action(Name).Execute();
		const FVector2D Size(640, 760);
		auto* Target = NewObject<UTextureRenderTarget2D>();
		if (!TestNotNull(TEXT("Real render target"), Target)) return false;
		Target->ClearColor = FLinearColor::Transparent;
		Target->InitCustomFormat(640, 760, PF_FloatRGBA, true);
		Target->UpdateResourceImmediate(true);
		Target->AddToRoot();
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			Renderer.DrawWidget(Target, F.Shell.ToSharedRef(), 1, Size, .016f); FlushRenderingCommands();
			const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
			FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
		}
		for (FName Tag : {FName("NativeSetup.Title"), FName("NativeSetup.Start"), FName("NativeSettings.AgentSetup.Picker"), FName("NativeSettings.AgentSetup.OpenAuth")})
		{
			const auto Widget = AgentHandoffControl(F.Shell.ToSharedRef(), Tag);
			if (!TestTrue(TEXT("Selected-agent handoff control exists"), Widget.IsValid())) continue;
			const auto G = Widget->GetCachedGeometry(); const auto Pos = G.GetAbsolutePosition(), Bounds = G.GetAbsoluteSize();
			TestTrue(Tag.ToString() + TEXT(" fits the compact settings pane"), Bounds.X > 0 && Bounds.Y > 0 && Pos.X >= 0 && Pos.Y >= 0
				&& Pos.X + Bounds.X <= Size.X + 1 && Pos.Y + Bounds.Y <= Size.Y + 1);
		}
		TArray<FColor> Pixels;
		FReadSurfaceDataFlags ReadFlags;
		ReadFlags.SetLinearToGamma(true);
		if (TestTrue(TEXT("Read actual handoff capture"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, ReadFlags)))
		{
			for (auto& Pixel : Pixels) Pixel.A = 255;
			TArray64<uint8> Png; FImageUtils::PNGCompressImageArray(640, 760, MakeArrayView(Pixels), Png);
			const FString File = Output / (F.Intent->GetView().RegistryId.IsEmpty() ? TEXT("custom-640.png") : TEXT("managed-640.png"));
			if (TestTrue(TEXT("Save handoff capture"), FFileHelper::SaveArrayToFile(Png, *File))) ++Captures;
		}
		Target->RemoveFromRoot();
	}
	TestEqual(TEXT("Both exact-agent diagnostics pages rendered"), Captures, 2);
	TestTrue(TEXT("Rendering performs no sign-in read, file check or chat start"), F.AuthProviders.IsEmpty() && F.AuthBuilds == 0 && F.Starts.IsEmpty());
	return true;
}
}
#endif
