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
class FNativeWheelHighIndexCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeWheelHighIndexCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		// Many source identities, only visible widgets. The large declared rows
		// isolate absolute-offset precision from source parsing or text wrapping.
		TArray<float> Heights; Heights.Init(192.0f, 65536);
		Heights[MarkerIndex] = Heights.Last() = 32768.0f;
		Page = CreateNativeWheelGeometryForTest(Heights);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native high-index wheel precision")))
			.ClientSize(FVector2D(640, 400))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); MarkChanged();
	}
	~FNativeWheelHighIndexCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 20.0)
		{ Test->AddError(FString::Printf(TEXT("High-index wheel exceeded deadline at step %d"), Step)); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Changed < 0.2 || GFrameCounter < ChangedFrame + 2) return false;
		if (Step == 0)
		{
			if (ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0).ViewportSize.Y <= 0) return false;
			// .5 is exactly representable in the existing float setup API. The
			// subsequent quarter-notch delta is too small at this absolute index.
			PositionNativeWheelGeometryAtOffsetForTest(Page.ToSharedRef(), 16384.5f);
			++Step; MarkChanged(); return false;
		}
		if (Step == 1)
		{
			Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex);
			if (!Before.bMarkerAvailable) return false;
			bool Valid = Test->TestTrue(TEXT("High-index fixture measures its declared tall row"), FMath::Abs(Before.MarkerSize.Y - 32768.0) <= 1.5);
			Valid &= Test->TestTrue(TEXT("Initial real marker starts halfway through the tall row"), FMath::Abs(Before.MarkerPosition.Y + 16384.0) <= 1.5);
			Valid &= Test->TestTrue(TEXT("High-index fixture constructs only a visible row window"), Before.ConstructedRows > 0 && Before.ConstructedRows <= 8);
			if (!Valid) { Cleanup(); return true; }
			if (!Route(-0.25f)) { Cleanup(); return true; }
			++Step; MarkChanged(); return false;
		}
		if (Step == 2)
		{
			const auto After = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex);
			const double Expected = -24.0 * Before.LayoutScale;
			const double Actual = After.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y;
			Test->TestTrue(TEXT("High-index quarter notch preserves the same real marker"), After.bMarkerAvailable);
			CheckStableGeometry(After);
			Test->TestTrue(TEXT("High-index quarter notch moves the physical marker by 24 logical units"), FMath::Abs(Actual - Expected) <= 1.5);
			Test->AddInfo(FString::Printf(TEXT("WheelHighIndex row=%d expectedPhysical=%.3f actualPhysical=%.3f constructed=%d"), MarkerIndex, Expected, Actual, After.ConstructedRows));
			if (!Route(0.25f)) { Cleanup(); return true; }
			++Step; MarkChanged(); return false;
		}
		if (Step == 3)
		{
			const auto Reversed = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex);
			Test->TestTrue(TEXT("High-index opposite notch returns the exact marker"), Reversed.bMarkerAvailable
				&& FMath::Abs(Reversed.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y) <= 1.5);
			CheckStableGeometry(Reversed);
			TailGenerationBefore = Reversed.GenerationCount;
			TailCorrectionsBefore = Reversed.BackfillCorrections;
			PositionNativeWheelGeometryAtTailForTest(Page.ToSharedRef()); ++Step; MarkChanged(); return false;
		}
		const auto Tail = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 65535);
		if (!Tail.bMarkerAvailable) return false;
		const auto FirstPaint = ReadNativeWheelFirstTailPaintForTest(Page.ToSharedRef());
		Test->TestTrue(TEXT("Tail captured the first normal child paint after its requested generation"), FirstPaint.bMarkerAvailable
			&& FirstPaint.GenerationCount == TailGenerationBefore + 1);
		const double FirstPaintGap = FirstPaint.MarkerPosition.Y + FirstPaint.MarkerSize.Y - FirstPaint.ViewportSize.Y;
		Test->TestTrue(TEXT("First painted oversized tail is already at the actual viewport bottom"), FirstPaint.bMarkerAvailable && FMath::Abs(FirstPaintGap) <= 1.5);
		Test->AddInfo(FString::Printf(TEXT("WheelHighIndexFirstPaint bottomGap=%.3f generation=%llu"), FirstPaintGap, FirstPaint.GenerationCount));
		const double BottomGap = Tail.MarkerPosition.Y + Tail.MarkerSize.Y - Tail.ViewportSize.Y;
		Test->TestTrue(TEXT("Large list keeps the declared oversized last row"), FMath::Abs(Tail.MarkerSize.Y - 32768.0) <= 1.5);
		Test->TestTrue(TEXT("65536-row tail ends at the actual viewport bottom"), FMath::Abs(BottomGap) <= 1.5);
		Test->TestTrue(TEXT("Large-list tail remains virtualized"), Tail.ConstructedRows > 0 && Tail.ConstructedRows <= 8);
		Test->TestTrue(TEXT("Exact tail uses one ordinary generation and no correction generation"), Tail.GenerationCount == TailGenerationBefore + 1);
		Test->TestTrue(TEXT("Exact tail repairs the authoritative double backfill publication"), Tail.BackfillCorrections == TailCorrectionsBefore + 1);
		Test->AddInfo(FString::Printf(TEXT("WheelHighIndexTail rows=65536 bottomGap=%.3f viewport=%.3f constructed=%d"), BottomGap, Tail.ViewportSize.Y, Tail.ConstructedRows));
		Cleanup(); return true;
	}
private:
	void CheckStableGeometry(const FNativeWheelGeometrySample& Sample)
	{
		Test->TestTrue(TEXT("High-index geometry keeps a finite positive scale"), FMath::IsFinite(Before.LayoutScale)
			&& Before.LayoutScale > 0.0 && FMath::IsFinite(Sample.LayoutScale) && Sample.LayoutScale > 0.0
			&& FMath::Abs(Sample.LayoutScale - Before.LayoutScale) <= 0.0001);
		Test->TestTrue(TEXT("High-index wheel preserves viewport and real marker height"), Sample.ViewportSize.Equals(Before.ViewportSize, 0.01f)
			&& FMath::Abs(Sample.MarkerSize.Y - Before.MarkerSize.Y) <= 1.5);
		const double Physical = Sample.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y;
		const double Logical = Sample.MarkerPosition.Y - Before.MarkerPosition.Y;
		Test->TestTrue(TEXT("High-index local and screen geometry agree"), FMath::Abs(Physical - Logical * Before.LayoutScale) <= 1.5);
	}
	bool Route(float Delta)
	{
		const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 80));
		const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
		if (!Test->TestTrue(TEXT("High-index wheel hit test belongs to the owned list"), Path.IsValid() && Path.ContainsWidget(Page.Get()))) return false;
		const FPointerEvent Event(0, Position, Position, TSet<FKey>(), FKey(), Delta, FModifierKeysState());
		Test->TestTrue(TEXT("High-index quarter-notch wheel is handled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Event, nullptr));
		return true; // Keep an independent tail measurement after an unhandled baseline wheel.
	}
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	static constexpr int32 MarkerIndex = 16384;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	FNativeWheelGeometrySample Before;
	double Started = FPlatformTime::Seconds(), Changed = 0;
	uint64 ChangedFrame = 0, TailGenerationBefore = 0, TailCorrectionsBefore = 0;
	int32 Step = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelHighIndexTest, "NeoStack.NativeChat.WheelHighIndexPrecisionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelHighIndexTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("High-index wheel test requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelHighIndexCheck(this)); return true;
}
}
#endif
