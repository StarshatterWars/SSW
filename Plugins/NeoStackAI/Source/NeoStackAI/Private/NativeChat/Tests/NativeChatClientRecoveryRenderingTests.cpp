// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "ImageCore.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Styling/WidgetStyle.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> RecoveryRenderControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	for (int32 I = 0; I < Root->GetChildren()->Num(); ++I)
		if (auto Found = RecoveryRenderControl(Root->GetChildren()->GetChildAt(I), Tag)) return Found;
	return {};
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientRecoveryRenderingTest, "NeoStack.NativeChat.ClientConnections.RecoveryRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeClientRecoveryRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackClientReadiness;
	if (!RequireNativeChatRendering(*this)) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 4)) return false;
	// Draw to a linear float target, then encode exactly once when reading PNG
	// pixels. The recommended 8-bit target/readback can add or omit that step.
	FWidgetRenderer Renderer(false, false);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeClientRecoveryRendering");
	IFileManager::Get().MakeDirectory(*Output, true);
	struct FCase { const TCHAR* Name; EClient Client; ESurface Surface; int32 Width; float Scale; bool Found, Choose, Unknown; bool Pending = false; };
	const FCase Cases[] = {
		{TEXT("missing-desktop-320.png"), EClient::Codex, ESurface::Desktop, 320, 1, false, false, false},
		{TEXT("missing-desktop-1024.png"), EClient::Codex, ESurface::Desktop, 1024, 1, false, false, false},
		{TEXT("found-desktop-320.png"), EClient::Copilot, ESurface::Desktop, 320, 1, true, false, false},
		{TEXT("found-desktop-1024.png"), EClient::Copilot, ESurface::Desktop, 1024, 1, true, false, false},
		{TEXT("cancelled-cli-320.png"), EClient::Antigravity, ESurface::CLI, 320, 1, false, false, true},
		{TEXT("cancelled-cli-1024.png"), EClient::Antigravity, ESurface::CLI, 1024, 1, false, false, true},
		{TEXT("choose-desktop-400.png"), EClient::Claude, ESurface::Desktop, 400, 1, false, true, false},
		{TEXT("found-unsupported-640.png"), EClient::Copilot, ESurface::Desktop, 640, 1, true, false, false},
		{TEXT("unknown-cli-320-dpi125.png"), EClient::Antigravity, ESurface::CLI, 320, 1.25f, false, false, true},
		{TEXT("checking-claude-cli-400.png"), EClient::Claude, ESurface::CLI, 400, 1, false, false, false, true}};
	int32 Captures = 0, WebsiteCalls = 0;
	FString Geometry = TEXT("capture,control,x,y,width,height\n");
	for (const auto& Case : Cases)
	{
		struct FPendingGate { FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset}; };
		const auto Gate = MakeShared<FPendingGate, ESPMode::ThreadSafe>();
		FNativeClientConnectionsFixture Fixture;
		Fixture.Input.Key.Client = Case.Client; Fixture.Input.Key.Surface = Case.Surface; Fixture.Input.Key.Environment = EEnvironment::Windows;
		Fixture.Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
		Fixture.Input.Candidates.Add({Case.Client, Case.Surface, ECandidateSource::ExplicitPath, Fixture.Input.Key.CanonicalProject / TEXT("fictional-app.exe")});
		Fixture.Jobs = &Jobs; Fixture.FileExists = [Found = Case.Found](const FString&) { return Found; };
		Fixture.bProjectSetupAvailable = Case.Client == EClient::Codex;
		Fixture.UseNativeChat = FSimpleDelegate::CreateLambda([] {});
		Fixture.OpenOfficialPage = [&](const FString&) { ++WebsiteCalls; };
		if (Case.Pending)
		{
			NeoStackClientConnection::FContext Context; Context.ProjectDirectory = Fixture.Input.Key.CanonicalProject;
			Fixture.ProjectSetup = Context;
			Fixture.SetupWorker = [Gate](const NeoStackClientConnection::FContext&, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>)
			{ Gate->Started->Trigger(); Gate->Release->Wait(10000); return NeoStackClientConnection::FResult(); };
		}
		const auto Panel = BuildNativeClientConnectionsForTest(MoveTemp(Fixture));
		if (Case.Pending) TestTrue(TEXT("Owned nested project check starts before pending readback"), Gate->Started->Wait(5000));
		const double End = FPlatformTime::Seconds() + 5;
		while (!Case.Pending && NativeClientCheckPendingForTest(Panel) && FPlatformTime::Seconds() < End)
		{ PollNativeClientCheckForTest(Panel); FPlatformProcess::Sleep(0.001f); }
		TestEqual(TEXT("Owned discovery is pending only for the intentionally held case"), NativeClientCheckPendingForTest(Panel), Case.Pending);
		if (Case.Unknown) CancelNativeClientCheckForTest(Panel);
		const auto Details = StaticCastSharedPtr<SExpandableArea>(RecoveryRenderControl(Panel, "NativeSettings.Client.Details"));
		TestTrue(TEXT("Explanations start in collapsed Details"), Details && !Details->IsExpanded());
		if ((Case.Unknown || Case.Choose) && Details) Details->SetExpanded(true);
		Panel->SlatePrepass(1);
		if (Case.Choose)
			if (const auto Button = RecoveryRenderControl(Panel, "NativeSettings.Client.Choose")) StaticCastSharedPtr<SButton>(Button)->SimulateClick();
		const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel];
		const FVector2D Pixels(Case.Width * Case.Scale, 1280 * Case.Scale);
		auto* Target = NewObject<UTextureRenderTarget2D>();
		if (!TestNotNull(TEXT("Real offscreen target"), Target)) { Gate->Release->Trigger(); ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown(); return false; }
		Target->ClearColor = FLinearColor::Transparent;
		Target->InitCustomFormat(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), PF_FloatRGBA, true);
		Target->UpdateResourceImmediate(true);
		Target->AddToRoot();
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			Renderer.DrawWidget(Target, Root, Case.Scale, Pixels, .016f); FlushRenderingCommands();
			const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
			FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
		}
		// Convert the linear float result to the PNG's display-space bytes.
		FReadSurfaceDataFlags ReadFlags;
		ReadFlags.SetLinearToGamma(true);
		TArray<FColor> Bitmap;
		if (TestTrue(TEXT("Read capture"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap, ReadFlags)))
		{
			const FColor ExpectedPanel = FNativeChatStyle::Get().Panel.GetTint(FWidgetStyle()).ToFColorSRGB();
			if (TestTrue(TEXT("Panel background sample exists"), !Bitmap.IsEmpty()))
			{
				const FColor Sample = Bitmap.Last();
				TestTrue(TEXT("Capture preserves theme background without double gamma"),
					FMath::Abs(int32(Sample.R) - ExpectedPanel.R) <= 2
					&& FMath::Abs(int32(Sample.G) - ExpectedPanel.G) <= 2
					&& FMath::Abs(int32(Sample.B) - ExpectedPanel.B) <= 2);
			}
			for (auto& Pixel : Bitmap) Pixel.A = 255;
			TArray64<uint8> Png; FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), MakeArrayView(Bitmap), Png);
			if (TestTrue(TEXT("Save capture"), FFileHelper::SaveArrayToFile(Png, *(Output / Case.Name)))) ++Captures;
		}
		if (Case.Pending)
		{
			for (FName Tag : {FName("NativeSettings.Client.Detail"), FName("NativeSettings.Client.Version"), FName("NativeSettings.Client.Recovery"), FName("NativeConnect.Status"), FName("NativeConnect.NextStep")})
			{
				const auto Label = RecoveryRenderControl(Panel, Tag);
				TestTrue(TEXT("Pending parent suppresses duplicate child/version instructions"), Label && Label->GetVisibility() == EVisibility::Collapsed);
			}
			for (FName Tag : {FName("NativeSettings.Client.Status"), FName("NativeSettings.Client.Cancel"), FName("NativeConnect.Cancel")})
			{
				const auto Control = RecoveryRenderControl(Panel, Tag);
				if (!TestTrue(TEXT("Pending headline and both independently owned cancellation actions remain visible"), Control && Control->GetVisibility().IsVisible())) continue;
				const auto G = Control->GetCachedGeometry(); const auto P = G.GetAbsolutePosition(), Size = G.GetAbsoluteSize();
				TestTrue(TEXT("Pending actions receive positive in-bounds allocation"), Size.X > 0 && Size.Y > 0 && P.X >= 0 && P.Y >= 0 && P.X + Size.X <= Pixels.X + 1 && P.Y + Size.Y <= Pixels.Y + 1);
				Geometry += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), Case.Name, *Tag.ToString(), P.X, P.Y, Size.X, Size.Y);
			}
		}
		else
		for (FName Tag : {FName("NativeSettings.Client.AppIcon"), FName("NativeSettings.Client.SurfaceIcon"), FName("NativeSettings.Client.Status"), FName("NativeSettings.Client.Choose"), FName("NativeSettings.Client.NativeChat"),
			FName("NativeSettings.Client.Recovery"), FName("NativeSettings.Client.Official"), FName("NativeSettings.Client.Handoff")})
		{
			const auto Control = RecoveryRenderControl(Panel, Tag);
			if (!TestTrue(TEXT("Recovery control exists"), Control.IsValid())) continue;
			if (!Case.Unknown && !Case.Choose && (Tag == FName("NativeSettings.Client.Recovery") || Tag == FName("NativeSettings.Client.Handoff") || Tag == FName("NativeSettings.Client.Choose") || Tag == FName("NativeSettings.Client.NativeChat"))) continue;
			const auto G = Control->GetCachedGeometry(); const auto P = G.GetAbsolutePosition(), Size = G.GetAbsoluteSize();
			TestTrue(FString(Case.Name) + TEXT(" ") + Tag.ToString() + TEXT(" fits"), Size.X > 0 && Size.Y > 0 && P.X >= 0 && P.Y >= 0 && P.X + Size.X <= Pixels.X + 1 && P.Y + Size.Y <= Pixels.Y + 1);
			Geometry += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), Case.Name, *Tag.ToString(), P.X, P.Y, Size.X, Size.Y);
		}
		Gate->Release->Trigger(); ShutdownNativeClientConnectionsForTest(Panel); Target->RemoveFromRoot();
	}
	Jobs.Shutdown(); FlushRenderingCommands();
	TestEqual(TEXT("All management recovery captures plus owned pending layout"), Captures, static_cast<int32>(UE_ARRAY_COUNT(Cases)));
	TestEqual(TEXT("Viewing/choosing never launches a website"), WebsiteCalls, 0);
	TestTrue(TEXT("Save geometry"), FFileHelper::SaveStringToFile(Geometry, *(Output / TEXT("geometry.csv"))));
	return true;
}
namespace
{
class FClientManagementPopupRender final : public IAutomationLatentCommand
{
public:
 explicit FClientManagementPopupRender(FAutomationTestBase* InTest) : Test(InTest)
 {
  SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
  Jobs.Start(1,4);
  Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12);
  Mount();
  Window = SNew(SWindow).Title(FText::FromString(TEXT("Connection management"))).ClientSize(FVector2D(320,900))[Root.ToSharedRef()];
  FSlateApplication::Get().AddWindow(Window.ToSharedRef(),true);
 }
 ~FClientManagementPopupRender() override { Cleanup(); }
 bool Update() override
 {
  if (FPlatformTime::Seconds() - Started > 45) { Test->AddError(TEXT("Management popup render timeout")); Cleanup(); return true; }
  if (GFrameCounter < After) return false;
  const float Width = Case % 2 ? 1024.f : 320.f;
  if (!Root->GetCachedGeometry().GetLocalSize().Equals(FVector2D(Width,900),3))
  {
   Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(Width,900)-Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
   After=GFrameCounter+4; return false;
  }
  PollNativeClientCheckForTest(Panel.ToSharedRef());
  if (NativeClientCheckPendingForTest(Panel.ToSharedRef())) return false;
  if (Phase == 0)
  {
   if (Case / 2 == 2) CancelNativeClientCheckForTest(Panel.ToSharedRef());
   Phase=1; After=GFrameCounter+4; return false;
  }
  if (Phase == 1)
  {
   const TCHAR* Names[] = {TEXT("missing"),TEXT("found-file"),TEXT("cancelled"),TEXT("unavailable"),TEXT("terminal")};
   Capture(Root.ToSharedRef(),FString::Printf(TEXT("%s-%d"),Names[Case/2],int32(Width)));
   for (FName Tag : {FName("NativeSettings.Client.App"),FName("NativeSettings.Client.Surface"),FName("NativeSettings.Client.Recheck"),FName("NativeSettings.Client.Status")})
   {
    const auto Widget=RecoveryRenderControl(Panel.ToSharedRef(),Tag);
    if (!Test->TestTrue(TEXT("Management control exists"),Widget.IsValid())) continue;
    const auto& G=Widget->GetCachedGeometry(); const auto& V=Root->GetCachedGeometry();
    const auto A=V.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector)), B=V.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
    Test->TestTrue(TEXT("Grouped controls fit actual viewport"),A.X>=0 && B.X<=V.GetLocalSize().X+1 && A.Y>=0 && B.Y<=V.GetLocalSize().Y+1);
   }
   for (FName Tag : {FName("NativeSettings.Client.AppValue"),FName("NativeSettings.Client.SurfaceValue")})
   {
    const auto Value=RecoveryRenderControl(Panel.ToSharedRef(),Tag);
    if (Test->TestTrue(TEXT("Selected identity is present"),Value.IsValid()))
     Test->TestTrue(TEXT("Short selected identity is fully readable at narrow and wide widths"),Value->GetDesiredSize().X <= Value->GetCachedGeometry().GetLocalSize().X + 1);
   }
   if (Case < 2) { OpenPicker("NativeSettings.Client.App"); Phase=2; After=GFrameCounter+4; return false; }
   return Next();
  }
  if (Phase == 2 || Phase == 3)
  {
   const auto Menu=Picker->GetMenuWindow();
   if (!Menu) return false;
   Capture(Menu.ToSharedRef(),FString::Printf(TEXT("%s-menu-%d"),Phase==2 ? TEXT("app") : TEXT("interface"),int32(Width)));
   Test->TestTrue(TEXT("Actual popup stays within narrow logical width"),Menu->GetClientSizeInScreen().X / (Menu->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()) <= Width+1);
   Picker->SetIsOpen(false); Picker.Reset();
   if (Phase==2) { OpenPicker("NativeSettings.Client.Surface"); Phase=3; After=GFrameCounter+4; return false; }
   return Next();
  }
  return false;
 }
private:
 void Mount()
 {
  using namespace NeoStackClientReadiness;
  if (Panel) ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef());
  FNativeClientConnectionsFixture F;
  F.Input.Key.Client=EClient::Codex; F.Input.Key.Surface=Case/2==4 ? ESurface::CLI : ESurface::Desktop;
  F.Input.Key.Environment=Case/2==3 ? EEnvironment::Remote : EEnvironment::Windows;
  F.Input.Key.CanonicalProject=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
  F.Input.Candidates.Add({EClient::Codex,F.Input.Key.Surface,ECandidateSource::ExplicitPath,F.Input.Key.CanonicalProject/TEXT("fictional.exe")});
  F.Jobs=&Jobs; F.FileExists=[Found=Case/2==1](const FString&) { return Found; };
  F.UseNativeChat=FSimpleDelegate::CreateLambda([] {});
  Panel=BuildNativeClientConnectionsForTest(MoveTemp(F)); Root->SetContent(Panel.ToSharedRef());
 }
 void OpenPicker(FName Tag)
 {
  Picker=StaticCastSharedPtr<SComboButton>(RecoveryRenderControl(Panel.ToSharedRef(),Tag));
  if (Picker) Picker->SetIsOpen(true,false); else Test->AddError(TEXT("Management picker missing"));
 }
 bool Next()
 {
  ++Case; if (Case==10) { Cleanup(); return true; }
  Mount(); Phase=0; After=GFrameCounter+4; return false;
 }
 void Capture(TSharedRef<SWidget> Widget,const FString& Name)
 {
  TArray<FColor> Pixels; FIntVector Size;
  if (!Test->TestTrue(TEXT("Real management renderer pixels"),FSlateApplication::Get().TakeScreenshot(Widget,Pixels,Size)&&!Pixels.IsEmpty())) return;
  const FString Path=FPaths::ProjectSavedDir()/TEXT("Automation/NativeClientManagementRendering")/(Name+TEXT(".png"));
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
  Test->TestTrue(TEXT("Management capture saved"),FImageUtils::SaveImageByExtension(*Path,FImageView(Pixels.GetData(),Size.X,Size.Y)));
 }
 void Cleanup()
 {
  if (Cleaned) return; Cleaned=true;
  if (Picker) Picker->SetIsOpen(false);
  if (Panel) ShutdownNativeClientConnectionsForTest(Panel.ToSharedRef());
  Jobs.Shutdown();
  if (Window) { Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); }
  Picker.Reset(); Panel.Reset(); Root.Reset(); Window.Reset();
  if (auto Focus=SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
 }
 FAutomationTestBase* Test; FNativeChatBackgroundJobs Jobs; TSharedPtr<SBorder> Root; TSharedPtr<SWidget> Panel;
 TSharedPtr<SWindow> Window; TSharedPtr<SComboButton> Picker; TWeakPtr<SWidget> SavedFocus;
 double Started=FPlatformTime::Seconds(); uint64 After=GFrameCounter+4; int32 Case=0,Phase=0; bool Cleaned=false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientManagementRenderingTest,"NeoStack.NativeChat.ClientConnections.ManagementRendering",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FNativeClientManagementRenderingTest::RunTest(const FString&)
{ if (!RequireNativeChatRendering(*this)) return false; ADD_LATENT_AUTOMATION_COMMAND(FClientManagementPopupRender(this)); return true; }

}
#endif
