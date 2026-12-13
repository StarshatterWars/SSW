// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatTutorialTestSupport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatDesign.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat::TutorialTests
{
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Holder = SNew(SBox);
		Show(ENativeTutorialTopic::Overview, ENativeTutorialLayout::Overview);
		Root = SNew(SDPIScaler).DPIScale(1.f)
			[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(16)
				[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16)
					[MakeNativeDesignHeading(FText::FromString(TEXT("A quick look around")),
						FText::FromString(TEXT("Optional videos. Your setup stays here.")), ENativeDesignIcon::Video)]
					+ SVerticalBox::Slot().AutoHeight()[Holder.ToSharedRef()]]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned NeoStack tutorial cards")))
			.ClientSize(FVector2D(320, 560))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FRendering() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 25)
		{
			Test->AddError(FString::Printf(TEXT("Tutorial rendering deadline at stage %d, requests=%d, copies=%d."), Stage, Requests, Copies));
			Capture(TEXT("failure")); return Finish();
		}
		if (GFrameCounter < SettleAfter) return false;
		const auto Watch = Button(Card.ToSharedRef(), "NativeTutorial.Watch");
		if (!Watch || Watch->GetCachedGeometry().GetLocalSize().X < 200) return false;
		switch (Stage)
		{
		case 0:
			if (!Bounds(Watch) || !Bounds(Find(Card.ToSharedRef(), "NativeTutorial.Context"), 8)) return Finish();
			if (!ThumbnailPixels()) return Finish();
			Test->TestEqual(TEXT("Paint/focus never starts video or browser"), Requests, 0);
			Capture(TEXT("overview-320"));
			if (!Press(Watch, true)) return Finish();
			Test->TestEqual(TEXT("Repeated Enter downs yield one handoff on release"), Requests, 1);
			Test->TestEqual(TEXT("Overview keyboard uses exact catalog URL"), LastUrl, FString(TEXT("https://www.youtube.com/watch?v=04GuUbWUgZs")));
			break;
		case 1:
		{
			const auto Copy = Button(Card.ToSharedRef(), "NativeTutorial.Copy");
			if (!Copy || Copy->GetCachedGeometry().GetLocalSize().Y < 20) return false;
			if (!Bounds(Copy) || !Bounds(Find(Card.ToSharedRef(), "NativeTutorial.Error"), 8)) return Finish();
			Capture(TEXT("browser-recovery-320"));
			if (!Press(Copy, false)) return Finish();
			Test->TestEqual(TEXT("Actual recovery control reaches clipboard boundary once"), Copies, 1);
			Test->TestEqual(TEXT("Copied URL remains exact selected tutorial"), LastCopy, LastUrl);
			Retained = Watch;
			Show(ENativeTutorialTopic::ClaudeCode, ENativeTutorialLayout::Compact);
			Retained->SimulateClick();
			Test->TestEqual(TEXT("Previous step cannot reopen a browser"), Requests, 1);
			break;
		}
		case 2:
			if (!Bounds(Watch) || !Bounds(Find(Card.ToSharedRef(), "NativeTutorial.Context"), 8)) return Finish();
			if (!ThumbnailPixels()) return Finish();
			Capture(TEXT("claude-code-320"));
			Root->SetDPIScale(1.25f);
			Window->Resize(FVector2D(400, 650) * Window->GetDPIScaleFactor());
			break;
		case 3:
			// SDPIScaler applies its factor to arranged children, not its own geometry.
			if (Card->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale() < 1.2f) return false;
			if (!Bounds(Watch) || !Bounds(Find(Card.ToSharedRef(), "NativeTutorial.Context"), 8)) return Finish();
			if (!ThumbnailPixels()) return Finish();
			if (!Focus(Watch)) return Finish();
			Capture(TEXT("claude-code-dpi125-focused"));
			if (!Press(Watch, false)) return Finish();
			Test->TestEqual(TEXT("Contextual card has its own exact video"), LastUrl, FString(TEXT("https://www.youtube.com/watch?v=WXhZCylkJJ0")));
			Test->TestEqual(TEXT("Each deliberate activation requests only one handoff"), Requests, 2);
			Card->Shutdown(); Watch->SimulateClick();
			Test->TestEqual(TEXT("Shutdown protects retained rendered action"), Requests, 2);
			return Finish();
		}
		++Stage; SettleAfter = GFrameCounter + 2; return false;
	}
private:
	bool ThumbnailPixels()
	{
		const auto Thumbnail = Find(Card.ToSharedRef(), "NativeTutorial.Thumbnail");
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Bundled thumbnail has actual visible renderer pixels"), Thumbnail
			&& FSlateApplication::Get().TakeScreenshot(Thumbnail.ToSharedRef(), Pixels, Size)
			&& Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return false;
		// Both pinned creator thumbnails contain substantial color. A missing
		// resource's white rectangle, dark frame and monochrome play icon cannot
		// satisfy this pixel oracle; it examines only the actual thumbnail area.
		int32 Chromatic = 0;
		for (const FColor& Pixel : Pixels)
			if (FMath::Max3(Pixel.R, Pixel.G, Pixel.B) - FMath::Min3(Pixel.R, Pixel.G, Pixel.B) > 24) ++Chromatic;
		const bool bArtwork = Chromatic > FMath::Max(32, Pixels.Num() / 100);
		if (!bArtwork) Capture(TEXT("missing-thumbnail"));
		return Test->TestTrue(TEXT("Real creator thumbnail artwork is painted, not an unresolved white brush"), bArtwork);
	}
	void Show(ENativeTutorialTopic Topic, ENativeTutorialLayout Layout)
	{
		if (Card) Card->Shutdown();
		Card = BuildNativeTutorialCard(Topic, Layout);
		FNativeTutorialTestAccess::OverrideHandoff(Card.ToSharedRef(), [this](const FString& Url)
			{ ++Requests; LastUrl = Url; return false; }, [this](const FString& Url) { ++Copies; LastCopy = Url; });
		Holder->SetContent(Card.ToSharedRef());
	}
	bool Bounds(const TSharedPtr<SWidget>& Widget, float MinHeight = 24)
	{
		if (!Test->TestTrue(TEXT("Current tutorial content is present"), Widget.IsValid())) return false;
		const auto& Outer = Root->GetCachedGeometry(); const auto& G = Widget->GetCachedGeometry();
		const auto A = Outer.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
		const auto B = Outer.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()));
		return Test->TestTrue(TEXT("Tutorial control/text fits narrow viewport without clipping"),
			A.X >= 0 && A.Y >= 0 && B.X <= Outer.GetLocalSize().X + 1 && B.Y <= Outer.GetLocalSize().Y + 1
			&& G.GetLocalSize().X > 0 && G.GetLocalSize().Y >= MinHeight);
	}
	bool Focus(const TSharedPtr<SWidget>& Widget)
	{
		if (!Test->TestTrue(TEXT("Action is laid out and enabled"), Widget && Widget->IsEnabled() && Widget->GetCachedGeometry().GetLocalSize().X > 0)) return false;
		FSlateApplication::Get().SetKeyboardFocus(Widget);
		return Test->TestTrue(TEXT("Actual tutorial action receives keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Widget);
	}
	bool Press(const TSharedPtr<SWidget>& Widget, bool bRepeat)
	{
		if (!Focus(Widget)) return false;
		const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Key);
		if (bRepeat)
		{
			const FKeyEvent Repeat(EKeys::Enter, FModifierKeysState(), 0, true, 0, 0);
			FSlateApplication::Get().ProcessKeyDownEvent(Repeat); FSlateApplication::Get().ProcessKeyDownEvent(Repeat);
			Test->TestEqual(TEXT("Holding Enter does not repeatedly open the browser"), Requests, 0);
		}
		return Test->TestTrue(TEXT("Native Enter down/up is handled"), Down && FSlateApplication::Get().ProcessKeyUpEvent(Key));
	}
	void Capture(const FString& Name)
	{
		if (!Root) return;
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Real tutorial card pixels captured"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size)
			&& Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Automation/NativeTutorialRendering") / (Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Tutorial screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (Card) Card->Shutdown();
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Card.Reset(); Retained.Reset(); Holder.Reset(); Root.Reset();
		if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (FSlateApplication::IsInitialized()) if (const auto Focused = SavedFocus.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focused.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focused);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SDPIScaler> Root;
	TSharedPtr<SBox> Holder;
	TSharedPtr<SNativeTutorialCard> Card;
	TSharedPtr<SButton> Retained;
	TWeakPtr<SWidget> SavedFocus;
	FString LastUrl, LastCopy;
	int32 Stage = 0, Requests = 0, Copies = 0;
	uint64 SettleAfter = GFrameCounter + 2;
	double Started = FPlatformTime::Seconds();
	bool bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTutorialRendering, "NeoStack.NativeChat.Tutorials.Rendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeTutorialRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::TutorialTests::FRendering(this)); return true;
}
#endif
