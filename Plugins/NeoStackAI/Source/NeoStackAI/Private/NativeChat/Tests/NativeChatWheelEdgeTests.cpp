// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatWheelGeometry.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat
{
namespace
{
class FNativeWheelEdgeCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeWheelEdgeCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		TArray<float> Heights;
		for (int32 Index = 0; Index < 16; ++Index) Heights.Add(Index % 2 == 0 ? 192.0f : 576.0f);
		Page = CreateNativeWheelGeometryForTest(Heights);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native wheel boundary reversals"))).ClientSize(TargetSize)[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); MarkChanged();
	}
	~FNativeWheelEdgeCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15)
		{ Test->AddError(TEXT("Wheel edge fixture exceeded finite deadline")); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Changed < 0.15 || GFrameCounter < ChangedFrame + 2) return false;
		if (Step == 0)
		{
			const auto Initial = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0);
			if (Initial.ViewportSize.Y <= 0) return false;
			if (!Initial.ViewportSize.Equals(TargetSize, 2) && Resizes < 3)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (TargetSize - Initial.ViewportSize) * Initial.LayoutScale);
				++Resizes; MarkChanged(); return false;
			}
			if (!Test->TestTrue(TEXT("Boundary fixture has actual 640 x 760 viewport"), Initial.ViewportSize.Equals(TargetSize, 2)))
			{ Cleanup(); return true; }
			PositionNativeWheelGeometryAtTailForTest(Page.ToSharedRef()); ++Step; MarkChanged(); return false;
		}
		if (Step == 1 || Step == 3)
		{
			const bool bTail = Step == 1;
			Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), bTail ? 15 : 0);
			if (!Before.bMarkerAvailable) return false;
			const double Edge = bTail ? Before.MarkerPosition.Y + Before.MarkerSize.Y - Before.ViewportSize.Y : Before.MarkerPosition.Y;
			if (!Test->TestTrue(bTail ? TEXT("Last real row is aligned at tail") : TEXT("First real row is aligned at top"), FMath::Abs(Edge) <= 1.5))
			{ Cleanup(); return true; }
			const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 40));
			const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			if (!Test->TestTrue(TEXT("Edge input hit test belongs to owned list"), Path.IsValid() && Path.ContainsWidget(Page.Get())))
			{ Cleanup(); return true; }
			const float Away = bTail ? 1.0f : -1.0f;
			const FPointerEvent Outward(0, Position, Position, TSet<FKey>(), FKey(), -Away, FModifierKeysState());
			Test->TestFalse(TEXT("Outward wheel at settled boundary stays unhandled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Outward, nullptr));
			const FPointerEvent First(0, Position, Position, TSet<FKey>(), FKey(), Away, FModifierKeysState());
			const FPointerEvent Reverse(0, Position, Position, TSet<FKey>(), FKey(), -Away, FModifierKeysState());
			const uint64 SameFrame = GFrameCounter;
			Test->TestTrue(TEXT("Wheel away from settled boundary is handled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(First, nullptr));
			Test->TestTrue(TEXT("Same-frame reversal back to boundary is handled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Reverse, nullptr));
			Test->TestEqual(TEXT("Direction reversal occurs before another frame"), GFrameCounter, SameFrame);
			++Step; MarkChanged(); return false;
		}
		const bool bTail = Step == 2;
		const auto After = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), bTail ? 15 : 0);
		if (!Test->TestTrue(TEXT("Same boundary marker remains generated"), After.bMarkerAvailable)) { Cleanup(); return true; }
		const double Pixels = After.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y;
		Test->TestTrue(bTail ? TEXT("Tail reversal returns to exact physical origin") : TEXT("Top reversal returns to exact physical origin"), FMath::Abs(Pixels) <= 1.5 * Before.LayoutScale);
		Test->AddInfo(FString::Printf(TEXT("WheelEdge boundary=%s netPhysical=%.4f scale=%.3f"), bTail ? TEXT("tail") : TEXT("top"), Pixels, Before.LayoutScale));
		if (bTail) { PositionNativeWheelGeometryForTest(Page.ToSharedRef(), 0); ++Step; MarkChanged(); return false; }
		Cleanup(); return true;
	}
private:
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FNativeWheelGeometrySample Before;
	const FVector2D TargetSize = FVector2D(640, 760);
	double Started = FPlatformTime::Seconds(), Changed = 0;
	uint64 ChangedFrame = 0;
	int32 Step = 0, Resizes = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelEdgeTest, "NeoStack.NativeChat.WheelEdgesRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelEdgeTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Wheel edge fixture requires initialized rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelEdgeCheck(this));
	return true;
}
}
#endif
