// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatWheelGeometry.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat
{
namespace
{
enum class EWheelGeometryExtension : uint8 { ScaleAndFraction, OversizedRow, NearTailReversal };
struct FExtendedWheelCase
{
	const TCHAR* Name;
	int32 StartRow;
	int32 MarkerRow;
	float Delta;
	bool bStartAtTail = false;
};

class FNativeWheelExtendedGeometryCheck final : public IAutomationLatentCommand
{
public:
	FNativeWheelExtendedGeometryCheck(FAutomationTestBase* InTest, EWheelGeometryExtension InMode)
		: Test(InTest), Mode(InMode)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Mode == EWheelGeometryExtension::OversizedRow)
		{
			Heights.Add(1536.0f);
			Cases.Add({ TEXT("one oversized row down from top"), 0, 0, -1.0f });
			Cases.Add({ TEXT("one oversized row up from tail"), 0, 0, 1.0f, true });
		}
		else
		{
			for (int32 Index = 0; Index < 16; ++Index) Heights.Add(Index % 2 == 0 ? 192.0f : 576.0f);
			if (Mode == EWheelGeometryExtension::ScaleAndFraction)
			{
				LocalScale = 1.5f;
				Cases.Add({ TEXT("scaled upward tall predecessor"), 6, 6, 1.0f });
				Cases.Add({ TEXT("scaled downward short row"), 6, 7, -1.0f });
				Cases.Add({ TEXT("scaled quarter notch upward"), 7, 7, 0.25f });
				Cases.Add({ TEXT("scaled quarter notch downward"), 6, 7, -0.25f });
			}
			else
			{
				TargetSize = FVector2D(640, 760);
				Cases.Add({ TEXT("first near-tail overshoot and same-frame reversal"), 14, 15, -1.0f });
			}
		}
		Page = CreateNativeWheelGeometryForTest(Heights);
		Scaler = SNew(SDPIScaler).DPIScale(LocalScale)[Page.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native wheel geometry extensions")))
			.ClientSize(TargetSize * LocalScale)[Scaler.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		MarkChanged();
	}
	~FNativeWheelExtendedGeometryCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15.0)
		{
			Test->AddError(FString::Printf(TEXT("Wheel extension exceeded 15-second deadline: mode=%d case=%d stage=%d"), int32(Mode), CaseIndex, Stage));
			Cleanup(); return true;
		}
		if (FPlatformTime::Seconds() - Changed < 0.15 || GFrameCounter < ChangedFrame + 2) return false;
		if (Stage == 0)
		{
			const auto Initial = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0);
			if (Initial.ViewportSize.X <= 0 || Initial.ViewportSize.Y <= 0) return false;
			if (!Initial.ViewportSize.Equals(TargetSize, 2) && Resizes < 3)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (TargetSize - Initial.ViewportSize) * Initial.LayoutScale);
				++Resizes; MarkChanged(); return false;
			}
			bool Valid = Test->TestTrue(TEXT("Extension has requested measured logical viewport"), Initial.ViewportSize.Equals(TargetSize, 2));
			const double ParentScale = Scaler->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
			Valid &= Test->TestTrue(TEXT("Owned scaler contributes its declared layout scale"), FMath::IsNearlyEqual(Initial.LayoutScale, ParentScale * LocalScale, 0.0001));
			if (Mode == EWheelGeometryExtension::ScaleAndFraction)
				Valid &= Test->TestTrue(TEXT("Scaled fixture actually runs at non-unit accumulated scale"), Initial.LayoutScale > 1.25);
			if (!Valid) { Cleanup(); return true; }
			Position(); return false;
		}
		const auto& Case = Cases[CaseIndex];
		const FString Prefix(Case.Name);
		if (Stage == 1)
		{
			const auto Start = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.StartRow);
			Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.MarkerRow);
			if (!Start.bMarkerAvailable || !Before.bMarkerAvailable) return false;
			bool Valid = Test->TestTrue(Prefix + TEXT(": start row retains declared real height"), FMath::Abs(Start.MarkerSize.Y - Heights[Case.StartRow]) <= 1.5);
			Valid &= Test->TestTrue(Prefix + TEXT(": marker retains declared real height"), FMath::Abs(Before.MarkerSize.Y - Heights[Case.MarkerRow]) <= 1.5);
			Valid &= Test->TestTrue(Prefix + TEXT(": marker intersects viewport before input"), Before.MarkerPosition.Y < Before.ViewportSize.Y && Before.MarkerPosition.Y + Before.MarkerSize.Y > 0);
			if (Case.bStartAtTail)
			{
				Valid &= Test->TestTrue(Prefix + TEXT(": actual last row ends at viewport bottom"), FMath::Abs(Before.MarkerPosition.Y + Before.MarkerSize.Y - Before.ViewportSize.Y) <= 1.5);
				Valid &= Test->TestTrue(Prefix + TEXT(": previous completed layout is at tail"), Before.bWasAtEndOfList);
			}
			else
				Valid &= Test->TestTrue(Prefix + TEXT(": start row aligned at exact top boundary"), FMath::Abs(Start.MarkerPosition.Y) <= 1.5);
			ExpectedLogical = double(Case.Delta) * 96.0;
			if (Mode == EWheelGeometryExtension::NearTailReversal)
			{
				// The tail gap is measured from actual row/viewport geometry. We do
				// not use an item offset or a second mapper as the distance oracle.
				const double Gap = Before.MarkerPosition.Y + Before.MarkerSize.Y - Before.ViewportSize.Y;
				double DeclaredRemainingHeight = 0.0;
				for (int32 Index = Case.StartRow; Index < Heights.Num(); ++Index) DeclaredRemainingHeight += Heights[Index];
				Test->AddInfo(FString::Printf(TEXT("WheelNearTailSetup gap=%.3f viewport=%.3f markerY=%.3f markerHeight=%.3f declaredRemaining=%.3f"),
					Gap, Before.ViewportSize.Y, Before.MarkerPosition.Y, Before.MarkerSize.Y, DeclaredRemainingHeight));
				Valid &= Test->TestFalse(Prefix + TEXT(": previous layout is not at the tail"), Before.bWasAtEndOfList);
				Valid &= Test->TestTrue(Prefix + TEXT(": first notch exceeds the real positive tail gap"), Gap > 0 && Gap < 96.0);
				// Window sizing admits two logical units of rounding; use the actual
				// measured viewport rather than assuming its nominal 760-unit height.
				Valid &= Test->TestTrue(Prefix + TEXT(": tail gap matches declared rows and measured viewport"),
					FMath::Abs(Gap - (DeclaredRemainingHeight - Before.ViewportSize.Y)) <= 1.5);
				// Downward input stops at the boundary, then upward input must
				// retain its full distance even before the next layout frame.
				ExpectedLogical = 96.0 - Gap;
			}
			const FVector2D Position = Page->GetCachedGeometry().LocalToAbsolute(FVector2D(64, 40));
			const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(Position, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			Valid &= Test->TestTrue(Prefix + TEXT(": real hit test belongs to owned list"), Path.IsValid() && Path.ContainsWidget(Page.Get()));
			if (!Valid) { Cleanup(); return true; }
			const uint64 InputFrame = GFrameCounter;
			const FPointerEvent First(0, Position, Position, TSet<FKey>(), FKey(), Case.Delta, FModifierKeysState());
			Test->TestTrue(Prefix + TEXT(": first wheel handled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(First, nullptr));
			if (Mode == EWheelGeometryExtension::NearTailReversal)
			{
				const FPointerEvent Reverse(0, Position, Position, TSet<FKey>(), FKey(), -Case.Delta, FModifierKeysState());
				Test->TestTrue(Prefix + TEXT(": reverse wheel handled"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Reverse, nullptr));
				Test->TestEqual(Prefix + TEXT(": reversal routed in the same frame"), GFrameCounter, InputFrame);
			}
			++Stage; MarkChanged(); return false;
		}
		const auto After = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), Case.MarkerRow);
		if (!Test->TestTrue(Prefix + TEXT(": same real marker remains generated"), After.bMarkerAvailable)) { Cleanup(); return true; }
		const double PhysicalTravel = After.MarkerAbsolutePosition.Y - Before.MarkerAbsolutePosition.Y;
		const double LogicalTravel = After.MarkerPosition.Y - Before.MarkerPosition.Y;
		const double ExpectedPhysical = ExpectedLogical * Before.LayoutScale;
		Test->TestTrue(Prefix + TEXT(": layout scale unchanged during input"), FMath::IsNearlyEqual(After.LayoutScale, Before.LayoutScale, 0.0001));
		Test->TestTrue(Prefix + TEXT(": same marker keeps its measured size"), After.MarkerSize.Equals(Before.MarkerSize, 1.5));
		Test->TestTrue(Prefix + TEXT(": physical movement equals requested distance after boundary clamping"), FMath::Abs(PhysicalTravel - ExpectedPhysical) <= 1.5 * Before.LayoutScale);
		Test->TestTrue(Prefix + TEXT(": physical and local geometry agree"), FMath::Abs(PhysicalTravel - LogicalTravel * Before.LayoutScale) <= 1.5 * Before.LayoutScale);
		if (Mode == EWheelGeometryExtension::OversizedRow)
			Test->TestEqual(Prefix + TEXT(": exactly one real row is generated"), After.ConstructedRows, 1);
		else
			Test->TestTrue(Prefix + TEXT(": source remains virtualized"), After.ConstructedRows > 0 && After.ConstructedRows < Heights.Num());
		Test->AddInfo(FString::Printf(TEXT("WheelExtended case='%s' scale=%.3f expectedPhysical=%.3f actualPhysical=%.3f actualLogical=%.3f previousAtEnd=%d constructed=%d"), Case.Name, Before.LayoutScale, ExpectedPhysical, PhysicalTravel, LogicalTravel, Before.bWasAtEndOfList, After.ConstructedRows));
		++Completed; ++CaseIndex;
		if (CaseIndex == Cases.Num())
		{
			Test->TestEqual(TEXT("All requested extension cases executed"), Completed, Cases.Num());
			Cleanup(); return true;
		}
		Position(); return false;
	}
private:
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Position()
	{
		if (Cases[CaseIndex].bStartAtTail) PositionNativeWheelGeometryAtTailForTest(Page.ToSharedRef());
		else PositionNativeWheelGeometryForTest(Page.ToSharedRef(), Cases[CaseIndex].StartRow);
		Stage = 1; MarkChanged();
	}
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget);
		Window->RequestDestroyWindow();
		Scaler.Reset(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin())
			if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	EWheelGeometryExtension Mode;
	TArray<float> Heights;
	TArray<FExtendedWheelCase> Cases;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SDPIScaler> Scaler;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FNativeWheelGeometrySample Before;
	FVector2D TargetSize = FVector2D(480, 400);
	float LocalScale = 1.0f;
	double Started = FPlatformTime::Seconds(), Changed = 0, ExpectedLogical = 0;
	uint64 ChangedFrame = 0;
	int32 Stage = 0, CaseIndex = 0, Completed = 0, Resizes = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelScaleAndFractionTest, "NeoStack.NativeChat.WheelScaleAndFractionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelScaleAndFractionTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Wheel scale fixture requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelExtendedGeometryCheck(this, EWheelGeometryExtension::ScaleAndFraction));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelOversizedRowTest, "NeoStack.NativeChat.WheelOversizedRowRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelOversizedRowTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Oversized wheel fixture requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelExtendedGeometryCheck(this, EWheelGeometryExtension::OversizedRow));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelNearTailReversalTest, "NeoStack.NativeChat.WheelNearTailReversalRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelNearTailReversalTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Near-tail wheel fixture requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelExtendedGeometryCheck(this, EWheelGeometryExtension::NearTailReversal));
	return true;
}
}
#endif
