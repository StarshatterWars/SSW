// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/Tests/NativeChatAntigravityTestFixture.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "ImageUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Styling/WidgetStyle.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAntigravityAppRendering, "NeoStack.NativeChat.ClientConnections.AntigravityAppRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAntigravityAppRendering::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	using namespace NeoStackClientReadiness;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 8)) return false;
	FWidgetRenderer Renderer(false, false);
	const FString Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativeAntigravityAppRendering");
	IFileManager::Get().MakeDirectory(*Output, true);
	struct FCase { EClient Client; ESurface Surface; int32 Width; float Scale; const TCHAR* Name; bool Recovery = false; };
	const FCase Cases[] = {{EClient::Antigravity, ESurface::Desktop, 320, 1, TEXT("antigravity-app-320.png")},
		{EClient::Antigravity, ESurface::Desktop, 480, 1.25f, TEXT("antigravity-app-480-dpi125.png")},
		{EClient::Antigravity, ESurface::Desktop, 320, 1, TEXT("antigravity-app-recovery-320.png"), true}};
	FString Geometry = TEXT("capture,control,x,y,width,height\n"); int32 Captures = 0;
	for (const auto& Case : Cases)
	{
		const auto Panel = BuildNativeClientConnectionsForTest(AntigravityTest::Inputs(Jobs,
			[Recovery = Case.Recovery](const NeoStackClientConnection::FContext& C, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>)
			{
				auto R = AntigravityTest::PreparedResult(C);
				if (Recovery) { R.Installation.State = NeoStackClientConnectionInstall::EState::RecoveryRequired;
					R.Installation.bOwnedEntryUnchanged = false; R.Installation.Message = FText::FromString(TEXT("Registration changed, but its ownership journal still needs reconciliation.")); }
				return R;
			}));
		SelectNativeClientForTest(Panel, Case.Client, Case.Surface);
		TestTrue(TEXT("Routed synthetic setup settled"), AntigravityTest::Settle(Panel, Jobs));
		TestTrue(TEXT("Shared skill retention visible"), AntigravityTest::Text(Panel, TEXT("NativeConnect.Scope")).Contains(TEXT("keeps shared skills")));
		// Scope and Remove live under the collapsed management disclosure.
		if (const auto Details = StaticCastSharedPtr<SExpandableArea>(AntigravityTest::Control(Panel, TEXT("NativeConnect.Details")))) Details->SetExpanded(true);
		const auto Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)[Panel];
		// The settings shell scrolls this content in a shorter viewport. Capture
		// the complete body here so narrow wrapping and remove impact are readable.
		const FVector2D Pixels(Case.Width * Case.Scale, 1280 * Case.Scale);
		auto* Target = NewObject<UTextureRenderTarget2D>();
		if (!TestNotNull(TEXT("Float rendering target"), Target)) { ShutdownNativeClientConnectionsForTest(Panel); Jobs.Shutdown(); return false; }
		Target->ClearColor = FLinearColor::Transparent;
		Target->InitCustomFormat(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), PF_FloatRGBA, true);
		Target->UpdateResourceImmediate(true); Target->AddToRoot();
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			Renderer.DrawWidget(Target, Root, Case.Scale, Pixels, .016f); FlushRenderingCommands();
			const auto SlateRenderer = FSlateApplication::Get().GetRenderer();
			FSlateRenderer::FScopedAcquireDrawBuffer Empty(*SlateRenderer); SlateRenderer->DrawWindows(Empty.GetDrawBuffer()); FlushRenderingCommands();
		}
		FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(true); TArray<FColor> Bitmap;
		if (TestTrue(TEXT("Real pixel readback"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Bitmap, ReadFlags)))
		{
			const FColor Expected = FNativeChatStyle::Get().Panel.GetTint(FWidgetStyle()).ToFColorSRGB();
			if (!Bitmap.IsEmpty())
			{
				const FColor Sample = Bitmap.Last();
				TestTrue(TEXT("No duplicate gamma transform"), FMath::Abs(int32(Sample.R) - Expected.R) <= 2 && FMath::Abs(int32(Sample.G) - Expected.G) <= 2 && FMath::Abs(int32(Sample.B) - Expected.B) <= 2);
			}
			for (auto& Pixel : Bitmap) Pixel.A = 255;
			TArray64<uint8> Png; FImageUtils::PNGCompressImageArray(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y), MakeArrayView(Bitmap), Png);
			if (TestTrue(TEXT("Save routed app capture"), FFileHelper::SaveArrayToFile(Png, *(Output / Case.Name)))) ++Captures;
		}
		for (FName Name : {FName("NativeConnect.Title"), FName("NativeConnect.Status"), FName("NativeConnect.NextStep"),
			FName("NativeConnect.Connect"), FName("NativeConnect.Remove"), FName("NativeConnect.Scope")})
		{
			const auto Widget = AntigravityTest::Control(Panel, Name);
			if (!TestTrue(TEXT("Real routed setup control exists"), Widget.IsValid())) continue;
			// Recovery hands the primary slot to Repair; a collapsed control has no geometry.
			if (!Widget->GetVisibility().IsVisible()) continue;
			const auto Position = Widget->GetCachedGeometry().GetAbsolutePosition();
			const auto Size = Widget->GetCachedGeometry().GetAbsoluteSize();
			TestTrue(FString(Case.Name) + TEXT(" ") + Name.ToString() + TEXT(" fits"), Size.X > 0 && Size.Y > 0 && Position.X >= 0 && Position.Y >= 0 && Position.X + Size.X <= Pixels.X + 1 && Position.Y + Size.Y <= Pixels.Y + 1);
			Geometry += FString::Printf(TEXT("%s,%s,%.2f,%.2f,%.2f,%.2f\n"), Case.Name, *Name.ToString(), Position.X, Position.Y, Size.X, Size.Y);
		}
		ShutdownNativeClientConnectionsForTest(Panel); Target->RemoveFromRoot();
	}
	Jobs.Shutdown(); FlushRenderingCommands();
	TestEqual(TEXT("Three app ready/recovery/narrow/DPI captures"), Captures, 3);
	TestTrue(TEXT("Save geometry"), FFileHelper::SaveStringToFile(Geometry, *(Output / TEXT("geometry.csv"))));
#endif
	return true;
}
}
#endif
