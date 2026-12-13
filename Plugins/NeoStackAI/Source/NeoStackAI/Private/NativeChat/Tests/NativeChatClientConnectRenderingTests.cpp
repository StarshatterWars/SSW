// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "ImageUtils.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "InputCoreTypes.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Styling/WidgetStyle.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindConnectRenderControl(const TSharedRef<SWidget>& Root, FName Tag)
{
 if (Root->GetTag() == Tag) return Root;
 auto* Children = Root->GetChildren();
 for (int32 I = 0; I < Children->Num(); ++I)
  if (auto Found = FindConnectRenderControl(Children->GetChildAt(I), Tag)) return Found;
 return nullptr;
}
struct FConnectRenderGate { FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset}; };
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientConnectRenderingTest, "NeoStack.NativeChat.ClientConnect.Rendering",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeClientConnectRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
 if (!TestTrue(TEXT("Slate and real renderer available"), FSlateApplication::IsInitialized() && GDynamicRHI != nullptr)) return false;
 AddInfo(FString::Printf(TEXT("Client connect rendering adapter: %s; vendor=%x"), *GRHIAdapterName, GRHIVendorId));
 if (FParse::Param(FCommandLine::Get(), TEXT("NSRequireAMDRendering")) && !TestEqual(TEXT("Explicit AMD validation"), GRHIVendorId, uint32(0x1002))) return false;
 FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
 FWidgetRenderer Renderer(false, false);
 const FString Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeClientConnectRendering");
 IFileManager::Get().MakeDirectory(*Output, true);
 FString Metrics = TEXT("image,tag,x,y,width,height\n");
 TMap<FString, FVector2D> ReadyOffsets;
 int32 Captures = 0;
	int32 ReviewNavigations = 0, UpdateNavigations = 0;
 for (const auto Route : {NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject, NeoStackClientConnectionInstall::ERoute::CodexProject, NeoStackClientConnectionInstall::ERoute::AntigravityProject, NeoStackClientConnectionInstall::ERoute::AntigravityPlugin})
 for (const FString State : {TEXT("ready"), TEXT("pending"), TEXT("conflict"), TEXT("recovery"), TEXT("skills"), TEXT("skills-kept"), TEXT("bundle")})
 for (int32 Width : {320, 400, 720}) for (float Scale : {1.0f, 1.25f})
 {
  const auto Gate = MakeShared<FConnectRenderGate, ESPMode::ThreadSafe>();
  const TCHAR* Client = Route == NeoStackClientConnectionInstall::ERoute::CodexProject ? TEXT("codex")
   : Route == NeoStackClientConnectionInstall::ERoute::AntigravityProject ? TEXT("antigravity-cli")
   : Route == NeoStackClientConnectionInstall::ERoute::AntigravityPlugin ? TEXT("antigravity-app") : TEXT("claude");
  NeoStackClientConnection::FContext Context; Context.Route = Route;
  Context.ProjectDirectory = TEXT("C:/Unreal Projects/Customer Workspace/Example Project");
	FNativeProjectSetupGuidance Guidance;
	Guidance.ReviewSkills = FSimpleDelegate::CreateLambda([&ReviewNavigations] { ++ReviewNavigations; });
	Guidance.OpenUpdates = FSimpleDelegate::CreateLambda([&UpdateNavigations] { ++UpdateNavigations; });
  const auto Panel = BuildNativeClientConnectSettingsForTest(Context, Jobs,
   [State, Gate](const NeoStackClientConnection::FContext&, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>)
   {
    using namespace NeoStackClientConnectionInstall;
    Gate->Started->Trigger(); if (State == TEXT("pending")) Gate->Release->Wait(10000);
    NeoStackClientConnection::FResult R; R.bCatalogAvailable = State != TEXT("bundle"); R.bBundledArtifactAvailable = State != TEXT("bundle"); R.bSkillsNeedReview = State == TEXT("skills-kept"); R.bSkillsRequired = true; R.bSkillsReady = State == TEXT("ready");
	if (State == TEXT("bundle")) R.BundleMessage = FText::FromString(TEXT("The bundled connector is unavailable or invalid. Update or repair the NeoStack plugin."));
    if (State == TEXT("skills")) R.SkillsMessage = FText::FromString(TEXT("Skill setup was interrupted. Select Connect to recover its saved work."));
    if (State == TEXT("skills-kept")) R.SkillsMessage = FText::FromString(TEXT("Your edited skills were preserved. Review the upstream version in Skills settings."));
    if (State == TEXT("conflict")) { R.Installation.State = EState::Conflict; R.Installation.bEntryPresent = true;
     R.Installation.Message = FText::FromString(TEXT("The project's MCP settings contain a different NeoStack connection. Existing settings were preserved, including entries owned by other tools.")); }
    else if (State == TEXT("recovery")) { R.Installation.State = EState::RecoveryRequired;
     R.Installation.Message = FText::FromString(TEXT("A previous setup recorded changes but did not finish recording ownership. Recover setup before trying another connection.")); }
    else { R.Installation.State = EState::Committed; R.Installation.bOwnedEntryUnchanged = true;
     R.Installation.bArtifactVerified = true; R.Installation.bEntryPresent = R.Installation.bOwnershipRecorded = true; R.bDesiredArtifactCurrent = true;
     R.Installation.Message = FText::FromString(TEXT("NeoStack's connector and this project's settings are ready.")); }
    return R;
	}, Guidance);
  SetNativeClientConnectAppLocated(Panel, true);
  const bool Started = Gate->Started->Wait(5000); TestTrue(TEXT("Injected worker started"), Started);
  if (State != TEXT("pending"))
  {
   bool Settled = false; const double End = FPlatformTime::Seconds() + 5;
   while (!Settled && FPlatformTime::Seconds() < End) { Settled = PollNativeClientConnectForTest(Panel); if (!Settled) FPlatformProcess::Sleep(0.001f); }
   TestTrue(TEXT("Rendered fixture result settled"), Settled);
  }
  const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel];
  const FVector2D Pixels(Width * Scale, 760 * Scale);
  auto* Target = NewObject<UTextureRenderTarget2D>();
  if (!TestNotNull(TEXT("Offscreen target"), Target)) { Gate->Release->Trigger(); ShutdownNativeClientConnectSettings(Panel); Jobs.Shutdown(); return false; }
  // Read a linear float target through one explicit gamma conversion, matching
  // the surrounding settings fixtures and the normal editor's panel tint.
  Target->ClearColor = FLinearColor::Transparent;
  Target->InitCustomFormat(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), PF_FloatRGBA, true);
  Target->UpdateResourceImmediate(true);
  Target->AddToRoot();
  const auto Details = StaticCastSharedPtr<SExpandableArea>(FindConnectRenderControl(Panel, "NativeConnect.Details"));

  TestTrue(TEXT("Every standalone client has a details disclosure"), Details.IsValid());
  if (Details) TestFalse(TEXT("Quiet connection details start collapsed"), Details->IsExpanded());
  // Keep all original state/width/DPI captures. Two bounded expanded readbacks
  // additionally prove management/source controls remain usable at 320/DPI125.
  const int32 Views = State == TEXT("ready") && Width == 320 ? 2 : 1;
  for (int32 View = 0; View < Views; ++View)
  {
  if (Details) Details->SetExpanded(View != 0);
  for (int32 Pass = 0; Pass < 4; ++Pass)
  {
   Renderer.DrawWidget(Target, Root, Scale, Pixels, 0.016f); FlushRenderingCommands();
   const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
   FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
  }
  const FString Name = (View ? TEXT("details-") : TEXT("")) + FString::Printf(TEXT("%s%s-%d-dpi%d.png"),
   Route == NeoStackClientConnectionInstall::ERoute::CodexProject ? TEXT("codex-") : TEXT(""), *State, Width, FMath::RoundToInt(Scale * 100));
  FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(true);
  TArray<FColor> Bitmap; const bool Read = Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap, ReadFlags);
  TestTrue(TEXT("Read rendered pixels"), Read);
  if (Read) {
   const FColor Expected = FNativeChatStyle::Get().Panel.GetTint(FWidgetStyle()).ToFColorSRGB();
   if (TestFalse(TEXT("Rendered capture contains pixels"), Bitmap.IsEmpty())) {
    const FColor Sample = Bitmap.Last();
    TestTrue(TEXT("Panel capture applies a single gamma transform"), FMath::Abs(int32(Sample.R) - Expected.R) <= 2 && FMath::Abs(int32(Sample.G) - Expected.G) <= 2 && FMath::Abs(int32(Sample.B) - Expected.B) <= 2);
   }
   for (auto& Pixel : Bitmap) Pixel.A = 255; TArray64<uint8> Png;
   FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), MakeArrayView(Bitmap), Png);
   if (TestTrue(TEXT("Write capture"), FFileHelper::SaveArrayToFile(Png, *(Output / Name)))) ++Captures; }
  for (FName Tag : {FName("NativeConnect.Status"), FName("NativeConnect.NextStep"), FName("NativeConnect.Connect"), FName("NativeConnect.Check"), FName("NativeConnect.Repair"), FName("NativeConnect.ReviewSkills"), FName("NativeConnect.OpenUpdates"), FName("NativeConnect.Remove"), FName("NativeConnect.Cancel")})
  {
   auto Control = FindConnectRenderControl(Panel, Tag); if (!TestTrue(TEXT("Control exists"), Control.IsValid())) continue;
   if (!Control->GetVisibility().IsVisible()) continue;
   if (Tag == FName("NativeConnect.Remove") && View == 0)
   { TestTrue(TEXT("Removal is retained under the closed management disclosure"), Details && !Details->IsExpanded()); continue; }
   const auto G = Control->GetCachedGeometry(); const auto P = G.GetAbsolutePosition(), Size = G.GetAbsoluteSize();
   TestTrue(Name + TEXT(" ") + Tag.ToString() + TEXT(" fits"), Size.X > 0 && Size.Y > 0 && P.X >= 0 && P.Y >= 0 && P.X + Size.X <= Pixels.X + 1 && P.Y + Size.Y <= Pixels.Y + 1);
   Metrics += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), *Name, *Tag.ToString(), P.X, P.Y, Size.X, Size.Y);
  }
  const auto Connect = FindConnectRenderControl(Panel, "NativeConnect.Connect"), Remove = FindConnectRenderControl(Panel, "NativeConnect.Remove");
  const auto Check = FindConnectRenderControl(Panel, "NativeConnect.Check");
  if (Check && State != TEXT("pending"))
  {
   for (FName RecoveryTag : {FName("NativeConnect.Repair"), FName("NativeConnect.ReviewSkills"), FName("NativeConnect.OpenUpdates")})
   {
    const auto Recovery = FindConnectRenderControl(Panel, RecoveryTag);
    if (Recovery && Recovery->GetVisibility().IsVisible())
     TestTrue(TEXT("Recovery precedes secondary inspection"), Recovery->GetCachedGeometry().GetAbsolutePosition().Y
      + Recovery->GetCachedGeometry().GetAbsoluteSize().Y <= Check->GetCachedGeometry().GetAbsolutePosition().Y + 0.5);
   }
  }
  if (Connect && Check && Connect->GetVisibility().IsVisible())
  {
   const auto& Design = FNativeChatDesign::Get();
   for (const auto IconKind : {ENativeDesignIcon::Connect, ENativeDesignIcon::Search})
   {
    const auto* Brush = NativeDesignIconBrush(IconKind);
    TestTrue(TEXT("Project action uses an existing native icon resource"), Brush && Brush->DrawAs != ESlateBrushDrawType::NoDrawType
     && IFileManager::Get().FileExists(*Brush->GetResourceName().ToString()));
   }
   const auto MainGeometry = Connect->GetCachedGeometry(), CheckGeometry = Check->GetCachedGeometry();
   TestTrue(Name + TEXT(" main actions have equal 32-unit hit heights"),
    FMath::IsNearlyEqual(MainGeometry.GetAbsoluteSize().Y, Design.PrimaryHeight * Scale, 0.5f)
    && FMath::IsNearlyEqual(CheckGeometry.GetAbsoluteSize().Y, Design.PrimaryHeight * Scale, 0.5f));
   TestTrue(Name + TEXT(" stacked action left edges align"),
    FMath::IsNearlyEqual(MainGeometry.GetAbsolutePosition().X, CheckGeometry.GetAbsolutePosition().X, 0.5f));
   TestEqual(TEXT("Check setup refuses only the pending operation"), Check->IsEnabled(), State != TEXT("pending"));
   FVector2D ConnectInsets;
   for (bool MainAction : {true, false})
   {
    const auto Icon = FindConnectRenderControl(Panel, MainAction ? "NativeConnect.ConnectIcon" : "NativeConnect.CheckIcon");
    const auto Label = FindConnectRenderControl(Panel, MainAction ? "NativeConnect.ConnectLabel" : "NativeConnect.CheckLabel");
    if (!TestTrue(TEXT("Both project actions retain their icon and label"), Icon.IsValid() && Label.IsValid())) continue;
    const auto ButtonGeometry = MainAction ? MainGeometry : CheckGeometry;
    const auto I = Icon->GetCachedGeometry(), L = Label->GetCachedGeometry();
    TestTrue(Name + TEXT(" action icon is 16 square and centered"),
     I.GetAbsoluteSize().Equals(FVector2D(Design.IconSize * Scale), 0.5f)
     && FMath::IsNearlyEqual(I.GetAbsolutePosition().Y + I.GetAbsoluteSize().Y * .5,
      ButtonGeometry.GetAbsolutePosition().Y + ButtonGeometry.GetAbsoluteSize().Y * .5, 0.5));
    TestTrue(Name + TEXT(" action text and icon share the vertical center"),
     FMath::IsNearlyEqual(L.GetAbsolutePosition().Y + L.GetAbsoluteSize().Y * .5,
      I.GetAbsolutePosition().Y + I.GetAbsoluteSize().Y * .5, 0.5));
    const FVector2D Insets(I.GetAbsolutePosition().X - ButtonGeometry.GetAbsolutePosition().X,
     L.GetAbsolutePosition().X - ButtonGeometry.GetAbsolutePosition().X);
    if (MainAction) ConnectInsets = Insets;
    else TestTrue(Name + TEXT(" icon and label leading insets match"), ConnectInsets.Equals(Insets, 0.5f));
    TestTrue(Name + TEXT(" action label stays inside its hit bounds"), L.GetAbsolutePosition().X >= ButtonGeometry.GetAbsolutePosition().X
     && L.GetAbsolutePosition().X + L.GetAbsoluteSize().X <= ButtonGeometry.GetAbsolutePosition().X + ButtonGeometry.GetAbsoluteSize().X + 0.5);
   }
   // Read actual paint, not just the declared style: the ready-state primary
   // must keep its filled brush.
   if (Read && State == TEXT("ready"))
   {
    auto ReadActionFill = [&](const FGeometry& G, FColor& Out)
    {
     const int32 X = FMath::RoundToInt(G.GetAbsolutePosition().X + 5.f * Scale);
     const int32 Y = FMath::RoundToInt(G.GetAbsolutePosition().Y + G.GetAbsoluteSize().Y * .5);
     const int32 Stride = FMath::RoundToInt(Pixels.X), Height = FMath::RoundToInt(Pixels.Y);
     if (!TestTrue(TEXT("Paint sample is inside the rendered action"), X >= 0 && X < Stride && Y >= 0 && Y < Height && Bitmap.IsValidIndex(Y * Stride + X))) return false;
     Out = Bitmap[Y * Stride + X]; return true;
    };
    auto NearColor = [](FColor A, FColor B)
    { return FMath::Abs(int32(A.R) - B.R) <= 4 && FMath::Abs(int32(A.G) - B.G) <= 4 && FMath::Abs(int32(A.B) - B.B) <= 4; };
    FColor Primary, Secondary;
    if (ReadActionFill(MainGeometry, Primary) && ReadActionFill(CheckGeometry, Secondary))
    {
     TestTrue(Name + TEXT(" ready Connect actually paints the primary fill"), NearColor(Primary, Design.PrimaryButton.Normal.GetTint(FWidgetStyle()).ToFColorSRGB()));
     // The secondary role is outline-only: its interior shows the card behind
     // it and must stay quieter than the primary fill, on any adapter or gamma.
     auto Luma = [](FColor C) { return 0.2126f * C.R + 0.7152f * C.G + 0.0722f * C.B; };
     auto NearSurface = [](FColor A, FColor B)
     { return FMath::Abs(int32(A.R) - B.R) <= 8 && FMath::Abs(int32(A.G) - B.G) <= 8 && FMath::Abs(int32(A.B) - B.B) <= 8; };
     TestTrue(Name + TEXT(" Check setup actually paints the quieter secondary surface"),
      NearSurface(Secondary, Design.Card.GetTint(FWidgetStyle()).ToFColorSRGB()) && Luma(Secondary) + 8.f < Luma(Primary));
     TestFalse(Name + TEXT(" primary and secondary fills remain visually distinct"), NearColor(Primary, Secondary));
    }
   }
  }
  if (Connect && Remove)
  {
   const auto Following = Check;
   const FVector2D Offset = Following->GetCachedGeometry().GetAbsolutePosition() - Connect->GetCachedGeometry().GetAbsolutePosition();
   const FString Key = FString::Printf(TEXT("%s-%d-%.2f"), Client, Width, Scale);
   if (State == TEXT("ready")) ReadyOffsets.Add(Key, Offset);
   if (State == TEXT("pending")) { const auto* Before = ReadyOffsets.Find(Key); TestTrue(TEXT("Pending cancel preserves the adjacent action allocation"), Before && Before->Equals(Offset, 0.1)); }
	TestEqual(TEXT("Connect permits ordinary setup but blocked recovery owns the primary action"), Connect->IsEnabled(), State == TEXT("ready") || State == TEXT("skills") || State == TEXT("skills-kept"));
  }
	if (View == 0 && State == TEXT("skills-kept"))
	{
		auto Review = FindConnectRenderControl(Panel, "NativeConnect.ReviewSkills");
		TestTrue(TEXT("Edited skills replace Connect with review recovery"), Review && Review->GetVisibility().IsVisible() && !Connect->GetVisibility().IsVisible());
		if (Review) { const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0); Review->OnKeyDown(Review->GetCachedGeometry(), Key); Review->OnKeyUp(Review->GetCachedGeometry(), Key); }
	}
	if (View == 0 && State == TEXT("bundle"))
	{
		auto Updates = FindConnectRenderControl(Panel, "NativeConnect.OpenUpdates");
		TestTrue(TEXT("Missing bundle replaces Connect with update recovery"), Updates && Updates->GetVisibility().IsVisible() && !Connect->GetVisibility().IsVisible());
		if (Updates) { const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0); Updates->OnKeyDown(Updates->GetCachedGeometry(), Key); Updates->OnKeyUp(Updates->GetCachedGeometry(), Key); }
	}
  }
  ShutdownNativeClientConnectSettings(Panel); Gate->Release->Trigger(); Target->RemoveFromRoot();
  const double End = FPlatformTime::Seconds() + 5; while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(0.001f);
  TestEqual(TEXT("Owned render work drained"), Jobs.GetOutstandingJobs(), 0);
 }
 Jobs.Shutdown(); FlushRenderingCommands();
	TestEqual(TEXT("Every edited-skill recovery routes to Skills"), ReviewNavigations, 24);
	TestEqual(TEXT("Every missing-bundle recovery routes to updates"), UpdateNavigations, 24);
 TestEqual(TEXT("All route/state/width/DPI captures plus narrow expanded details"), Captures, 176);
 TestTrue(TEXT("Geometry saved"), FFileHelper::SaveStringToFile(Metrics, *(Output / TEXT("geometry.csv"))));
 return true;
}
}
#endif
