// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/Tests/NativeChatClaudeDesktopTestFixture.h"
#include "NativeChat/NativeChatStyle.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Styling/WidgetStyle.h"
namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopChatRendering, "NeoStack.NativeChat.DesktopChat.Rendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeDesktopChatRendering::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	using namespace DesktopChatTest;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 8)) return false;
	FWidgetRenderer Renderer(false, false);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeDesktopChatRendering");
	IFileManager::Get().MakeDirectory(*Output, true);
	struct FCase { int32 Width; float Scale; bool Opened; bool Guided; const TCHAR* Name; };
	const FCase Cases[] = {{320, 1, false, false, TEXT("desktop-chat-import-320.png")}, {480, 1.25f, true, false, TEXT("desktop-chat-consent-480-dpi125.png")}, {320, 1, false, true, TEXT("guided-import-320.png")}, {480, 1.25f, true, true, TEXT("guided-consent-480-dpi125.png")}};
	int32 Captures = 0; FString Geometry = TEXT("capture,control,x,y,width,height\n");
	for (const auto& Case : Cases)
	{
		FNativeClientGuidance Guidance; Guidance.bGuided = Case.Guided;
		const auto Panel = BuildNativeClientConnectionsForTest(Inputs(Jobs, [Opened = Case.Opened](const auto&, auto, TFunctionRef<bool()>) { return Prepared(Opened); }), Guidance);
		TestTrue(TEXT("Routed app discovery settled"), Settle(Panel, Jobs));
		const auto Connect = Control(Panel, TEXT("NativeConnect.DesktopChat.Connect"));
		if (TestTrue(TEXT("Actual Connect exists"), Connect.IsValid())) TestTrue(TEXT("Actual Connect action"), Press(Connect.ToSharedRef()));
		TestTrue(TEXT("Routed package worker settled"), Settle(Panel, Jobs));
		const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel];
		const FVector2D Pixels(Case.Width * Case.Scale, 1400 * Case.Scale);
		auto* Target = NewObject<UTextureRenderTarget2D>();
		if (!TestNotNull(TEXT("Float render target"), Target)) { ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown(); return false; }
		Target->ClearColor = FLinearColor::Transparent; Target->InitCustomFormat(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), PF_FloatRGBA, true);
		Target->UpdateResourceImmediate(true); Target->AddToRoot();
		const auto Details = StaticCastSharedPtr<SExpandableArea>(Control(Panel, Case.Guided ? "NativeSettings.Client.Details" : "NativeConnect.DesktopChat.Details"));
		TestTrue(TEXT("Desktop Chat has initially quiet project/package details"), Details && !Details->IsExpanded());
		TestFalse(TEXT("Prepared route hides redundant Connect"), Connect->GetVisibility().IsVisible());
		for (int32 View = 0; View < 2; ++View)
		{
		if (Details) Details->SetExpanded(View != 0);
		const FString CaptureName = (View ? TEXT("details-") : TEXT("")) + FString(Case.Name);
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			Renderer.DrawWidget(Target, Root, Case.Scale, Pixels, .016f); FlushRenderingCommands();
			const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
			FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
		}
		FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(true); TArray<FColor> Bitmap;
		if (TestTrue(TEXT("Real rendered pixels"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap, ReadFlags)))
		{
			const FColor Expected = FNativeChatStyle::Get().Panel.GetTint(FWidgetStyle()).ToFColorSRGB();
			if (!Bitmap.IsEmpty()) { const auto Sample = Bitmap.Last(); TestTrue(TEXT("Single gamma transform"), FMath::Abs(int32(Sample.R) - Expected.R) <= 2 && FMath::Abs(int32(Sample.G) - Expected.G) <= 2 && FMath::Abs(int32(Sample.B) - Expected.B) <= 2); }
			for (auto& Pixel : Bitmap) Pixel.A = 255;
			TArray64<uint8> Png; FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), MakeArrayView(Bitmap), Png);
			if (TestTrue(TEXT("Save Desktop Chat route capture"), FFileHelper::SaveArrayToFile(Png, *(Output / CaptureName)))) ++Captures;
		}
		for (FName Name : {FName("NativeConnect.DesktopChat.Open"), FName("NativeConnect.DesktopChat.Show"),
			FName("NativeConnect.DesktopChat.Status"), FName("NativeConnect.DesktopChat.Package"), FName("NativeConnect.DesktopChat.CopyProject")})
		{
			const auto W = Control(Panel, Name); if (!TestTrue(TEXT("Routed control exists"), W.IsValid())) continue;
			if (View == 0 && (Name == FName("NativeConnect.DesktopChat.Package") || Name == FName("NativeConnect.DesktopChat.CopyProject"))) continue;
			const auto Position = W->GetCachedGeometry().GetAbsolutePosition(), Size = W->GetCachedGeometry().GetAbsoluteSize();
			TestTrue(CaptureName + TEXT(" ") + Name.ToString() + TEXT(" fits"), Size.X > 0 && Size.Y > 0 && Position.X >= 0 && Position.Y >= 0 && Position.X + Size.X <= Pixels.X + 1 && Position.Y + Size.Y <= Pixels.Y + 1);
			Geometry += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), *CaptureName, *Name.ToString(), Position.X, Position.Y, Size.X, Size.Y);
		}
		}
		ShutdownNativeClientConnectionsForTest(Panel); Target->RemoveFromRoot();
	}
	Jobs.Shutdown(); FlushRenderingCommands(); TestEqual(TEXT("Standalone and guided compact/DPI states with details"), Captures, 8);
	TestTrue(TEXT("Save geometry evidence"), FFileHelper::SaveStringToFile(Geometry, *(Output / TEXT("geometry.csv")))); return true;
}
}
#endif
