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
class FNativeWheelTailInvalidationCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeWheelTailInvalidationCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		TArray<float> Heights; for (int32 Index = 0; Index < 16; ++Index) Heights.Add(Index % 2 ? 576.0f : 192.0f);
		Page = CreateNativeWheelGeometryForTest(Heights);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native wheel tail validity"))).ClientSize(TargetSize)[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); MarkChanged();
	}
	~FNativeWheelTailInvalidationCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15.0) { Test->AddError(TEXT("Tail validity fixture exceeded bounded deadline")); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Changed < 0.15 || GFrameCounter < ChangedFrame + 2) return false;
		if (Step == 0)
		{
			const auto Initial = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0);
			if (Initial.ViewportSize.Y <= 0) return false;
			if (!Initial.ViewportSize.Equals(TargetSize, 2) && Resizes < 3)
			{ Window->Resize(Window->GetClientSizeInScreen() + (TargetSize - Initial.ViewportSize) * Initial.LayoutScale); ++Resizes; MarkChanged(); return false; }
			if (!Test->TestTrue(TEXT("Validity fixture has actual viewport"), Initial.ViewportSize.Equals(TargetSize, 2))) { Cleanup(); return true; }
			PositionNativeWheelGeometryForTest(Page.ToSharedRef(), 14); ++Step; MarkChanged(); return false;
		}
		if (Step >= 2)
		{
			const auto Sample = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 15);
			if (Step == 4)
			{
				Test->TestTrue(TEXT("Huge return retains known tail bound"), Sample.bHasCurrentTailBound);
				Test->TestTrue(TEXT("Huge return restores actual final row"), Sample.bMarkerAvailable);
				if (Sample.bMarkerAvailable) Test->TestTrue(TEXT("Huge return ends at exact measured viewport tail"), FMath::Abs(Sample.MarkerPosition.Y + Sample.MarkerSize.Y - Sample.ViewportSize.Y) <= 1.5);
				Cleanup(); return true;
			}
			if (!Test->TestTrue(TEXT("Unchanged data retains known bound across wheel layout"), Sample.bHasCurrentTailBound)) { Cleanup(); return true; }
			if (Step == 3) Test->TestFalse(TEXT("Away layout no longer generates the source final row"), Sample.bMarkerAvailable);
			const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 40));
			const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			if (!Test->TestTrue(TEXT("Away/return input hit-tests owned list"), Path.IsValid() && Path.ContainsWidget(Page.Get()))) { Cleanup(); return true; }
			const FPointerEvent Wheel(0, Position, Position, TSet<FKey>(), FKey(), Step == 2 ? 7.0f : -1000.0f, FModifierKeysState());
			Test->TestTrue(TEXT("Away/return input is accepted"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Wheel, nullptr));
			++Step; MarkChanged(); return false;
		}
		const auto Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 15);
		if (!Before.bMarkerAvailable) return false;
		if (ExpectedChangedHeight > 0.0)
		{
			Test->TestTrue(TEXT("Prior model change produces the new actual row height on normal layout"), FMath::Abs(Before.MarkerSize.Y - ExpectedChangedHeight) <= 1.5);
			ExpectedChangedHeight = 0.0;
		}
		if (!Test->TestTrue(TEXT("Fresh real generation establishes tail bound"), Before.bHasCurrentTailBound)) { Cleanup(); return true; }
		const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 40));
		const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
		if (!Test->TestTrue(TEXT("Input belongs to owned list"), Path.IsValid() && Path.ContainsWidget(Page.Get()))) { Cleanup(); return true; }
		const uint64 InputFrame = GFrameCounter;
		const FPointerEvent Up(0, Position, Position, TSet<FKey>(), FKey(), 1.0f, FModifierKeysState());
		Test->TestTrue(TEXT("Wheel starts pending layout"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Up, nullptr));
		Test->TestTrue(TEXT("Ordinary wheel layout request preserves bound mid-burst"), ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 15).bHasCurrentTailBound);
		ChangeNativeWheelGeometryStampForTest(Page.ToSharedRef(), CaseIndex);
		if (CaseIndex == 0 || CaseIndex == 1) ExpectedChangedHeight = Before.MarkerSize.Y + 96.0;
		Test->TestFalse(Names[CaseIndex], ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 15).bHasCurrentTailBound);
		Test->TestEqual(TEXT("Mutation invalidates before another normal tick"), GFrameCounter, InputFrame);
		++CaseIndex;
		if (CaseIndex == UE_ARRAY_COUNT(Names))
		{
			Test->TestEqual(TEXT("All validity changes executed"), CaseIndex, int32(UE_ARRAY_COUNT(Names)));
			PositionNativeWheelGeometryForTest(Page.ToSharedRef(), 14); Step = 2; MarkChanged(); return false;
		}
		PositionNativeWheelGeometryForTest(Page.ToSharedRef(), 14); MarkChanged(); return false;
	}
private:
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	static constexpr const TCHAR* Names[] = {
		TEXT("Text projection revision invalidates bound immediately"), TEXT("Expansion revision invalidates bound immediately"),
		TEXT("Owner wrap-width change invalidates before new geometry"), TEXT("Typography stamp change invalidates before new layout"),
		TEXT("Same-count final source replacement invalidates bound"), TEXT("Explicit source refresh invalidates bound")};
	FAutomationTestBase* Test;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	const FVector2D TargetSize = FVector2D(640, 760);
	double Started = FPlatformTime::Seconds(), Changed = 0, ExpectedChangedHeight = 0; uint64 ChangedFrame = 0;
	int32 Step = 0, CaseIndex = 0, Resizes = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelTailInvalidationTest, "NeoStack.NativeChat.WheelTailInvalidationRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelTailInvalidationTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Wheel validity requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelTailInvalidationCheck(this)); return true;
}
}
#endif
