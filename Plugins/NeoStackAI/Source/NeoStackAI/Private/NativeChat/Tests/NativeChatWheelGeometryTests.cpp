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
struct FWheelGeometryCase
{
	const TCHAR* Name;
	int32 StartRow;
	int32 MarkerRow;
	float Delta;
	int32 Events;
};

// These are real list geometries, not a second implementation of scroll math.
// The marker is measured before/after and remains generated in each case.
constexpr FWheelGeometryCase Cases[] =
{
	{TEXT("up at short row with tall predecessor"), 6, 6, 1.0f, 1},
	{TEXT("up at tall row with short predecessor"), 7, 7, 1.0f, 1},
	{TEXT("down at short row with tall successor"), 6, 7, -1.0f, 1},
	{TEXT("down at tall row with short successor"), 7, 8, -1.0f, 1},
	{TEXT("same-frame down burst crosses short row"), 6, 7, -1.0f, 3},
	{TEXT("same-frame down burst crosses tall row"), 7, 8, -1.0f, 7},
	{TEXT("same-frame up burst crosses tall predecessor"), 6, 6, 1.0f, 3},
	{TEXT("same-frame up burst crosses short predecessor"), 7, 7, 1.0f, 3},
};

class FNativeWheelGeometryCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeWheelGeometryCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		for (int32 Index = 0; Index < 16; ++Index) Heights.Add(Index % 2 == 0 ? 192.0f : 576.0f);
		Page = CreateNativeWheelGeometryForTest(Heights);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native mixed-height wheel geometry test")))
			.ClientSize(TargetSize)[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter;
	}
	~FNativeWheelGeometryCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20)
		{
			Test->AddError(FString::Printf(TEXT("Wheel geometry fixture exceeded 20 seconds: case=%d stage=%d"), CaseIndex, Stage));
			Cleanup(); return true;
		}
		if (Now - Changed < 0.15 || GFrameCounter < ChangedFrame + 2) return false;
		if (Stage == 0)
		{
			const auto Geometry = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0);
			if (Geometry.ViewportSize.X <= 0 || Geometry.ViewportSize.Y <= 0) return false;
			if (!Geometry.ViewportSize.Equals(TargetSize, 2) && ResizeAttempts < 3)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (TargetSize - Geometry.ViewportSize) * Geometry.LayoutScale);
				++ResizeAttempts; MarkChanged(); return false;
			}
			if (!Test->TestTrue(TEXT("Actual owned list is 640 x 760 logical units"), Geometry.ViewportSize.Equals(TargetSize, 2)))
			{ Cleanup(); return true; }
			Position(); return false;
		}
		const FWheelGeometryCase& Case = Cases[CaseIndex];
		if (Stage == 1)
		{
			const auto Start = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.StartRow);
			Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.MarkerRow);
			if (!Start.bMarkerAvailable || !Before.bMarkerAvailable) return false;
			const FString Prefix(Case.Name);
			bool Valid = Test->TestTrue(Prefix + TEXT(": real start row is aligned at exact top boundary"), FMath::Abs(Start.MarkerPosition.Y) <= 1.5);
			Valid &= Test->TestTrue(Prefix + TEXT(": start row has its actual declared height"), FMath::Abs(Start.MarkerSize.Y - Heights[Case.StartRow]) <= 1.5);
			Valid &= Test->TestTrue(Prefix + TEXT(": marker has its actual declared height"), FMath::Abs(Before.MarkerSize.Y - Heights[Case.MarkerRow]) <= 1.5);
			Valid &= Test->TestTrue(Prefix + TEXT(": marker intersects owned viewport before wheel"), Before.MarkerPosition.Y < Before.ViewportSize.Y && Before.MarkerPosition.Y + Before.MarkerSize.Y > 0);
			const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 40));
			const FWidgetPath Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			Valid &= Test->TestTrue(Prefix + TEXT(": actual pointer hit test belongs to the owned fixture"), Path.IsValid() && Path.ContainsWidget(Page.Get()));
			if (!Valid) { Cleanup(); return true; }
			// Intentionally no tick, layout call, or intermediate reposition between
			// burst events. This exercises accumulation before the next Slate frame.
			const uint64 BurstFrame = GFrameCounter;
			const double RouteStarted = FPlatformTime::Seconds();
			for (int32 Index = 0; Index < Case.Events; ++Index)
			{
				const FPointerEvent Wheel(0, Position, Position, TSet<FKey>(), FKey(), Case.Delta, FModifierKeysState());
				Test->TestTrue(Prefix + FString::Printf(TEXT(": routed wheel %d handled"), Index + 1), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Wheel, nullptr));
			}
			RouteMilliseconds = (FPlatformTime::Seconds() - RouteStarted) * 1000.0;
			Test->TestEqual(Prefix + TEXT(": burst stays in one frame"), GFrameCounter, BurstFrame);
			++Stage; MarkChanged(); return false;
		}
		const auto After = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.MarkerRow);
		const FString Prefix(Case.Name);
		if (!Test->TestTrue(Prefix + TEXT(": same marker remains in the actual generated list"), After.bMarkerAvailable))
		{ Cleanup(); return true; }
		const double ExpectedLogical = double(Case.Delta) * 96.0 * Case.Events;
		const double ExpectedPhysical = ExpectedLogical * Before.LayoutScale;
		const double PhysicalTravel = After.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y;
		const double LogicalTravel = After.MarkerPosition.Y - Before.MarkerPosition.Y;
		Test->TestTrue(Prefix + TEXT(": viewport scale remains unchanged"), FMath::IsNearlyEqual(After.LayoutScale, Before.LayoutScale, 0.0001));
		Test->TestTrue(Prefix + TEXT(": unchanged row keeps its measured height"), FMath::Abs(After.MarkerSize.Y - Before.MarkerSize.Y) <= 1.5);
		Test->TestTrue(Prefix + TEXT(": wheel travels requested screen pixels"), FMath::Abs(PhysicalTravel - ExpectedPhysical) <= 1.5 * Before.LayoutScale);
		Test->TestTrue(Prefix + TEXT(": local displacement agrees with screen displacement"), FMath::Abs(PhysicalTravel - LogicalTravel * Before.LayoutScale) <= 1.5 * Before.LayoutScale);
		Test->TestTrue(Prefix + TEXT(": list remains virtualized"), After.ConstructedRows > 0 && After.ConstructedRows < Heights.Num());
		Test->AddInfo(FString::Printf(TEXT("WheelGeometry case='%s' events=%d frameRouteMs=%.4f scale=%.3f expectedPhysical=%.3f actualPhysical=%.3f actualLogical=%.3f markerBeforeY=%.3f markerAfterY=%.3f constructed=%d"),
			Case.Name, Case.Events, RouteMilliseconds, Before.LayoutScale, ExpectedPhysical, PhysicalTravel, LogicalTravel, Before.MarkerPosition.Y, After.MarkerPosition.Y, After.ConstructedRows));
		++CompletedCases; ++CaseIndex;
		if (CaseIndex == UE_ARRAY_COUNT(Cases))
		{
			Test->TestEqual(TEXT("All mixed-height boundary and burst cases executed"), CompletedCases, int32(UE_ARRAY_COUNT(Cases)));
			Cleanup(); return true;
		}
		Position(); return false;
	}
private:
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Position() { PositionNativeWheelGeometryForTest(Page.ToSharedRef(), Cases[CaseIndex].StartRow); Stage = 1; MarkChanged(); }
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget);
		Window->RequestDestroyWindow();
		Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TArray<float> Heights;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FNativeWheelGeometrySample Before;
	const FVector2D TargetSize = FVector2D(640, 760);
	double Started = FPlatformTime::Seconds(), Changed = 0, RouteMilliseconds = 0;
	uint64 ChangedFrame = 0;
	int32 CaseIndex = 0, CompletedCases = 0, Stage = 0, ResizeAttempts = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelGeometryTest, "NeoStack.NativeChat.WheelGeometryRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelGeometryTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Wheel geometry test requires initialized rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelGeometryCheck(this));
	return true;
}
}
#endif
