// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatWheelGeometry.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindKeyboardTranscript(const TSharedRef<SWidget>& Root)
{
	if (Root->GetTag() == FName("NativeChat.WheelGeometry.List")) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindKeyboardTranscript(Children->GetChildAt(Index))) return Found;
	return nullptr;
}

class FNativeKeyboardPagingCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeKeyboardPagingCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		TArray<float> Heights; Heights.Init(192.0f, 65536);
		Heights[MarkerIndex] = Heights.Last() = 32768.0f;
		Page = CreateNativeWheelGeometryForTest(Heights);
		List = FindKeyboardTranscript(Page.ToSharedRef());
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native transcript keyboard paging")))
			.ClientSize(FVector2D(640, 460))
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1)[Page.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(60)
					[SAssignNew(Composer, SMultiLineEditableText).Text(FText::FromString(Draft))]]];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); MarkChanged();
	}
	~FNativeKeyboardPagingCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 20.0)
		{ Test->AddError(FString::Printf(TEXT("Keyboard paging exceeded deadline at step %d"), Step)); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Changed < 0.15 || GFrameCounter < ChangedFrame + 2) return false;
		if (Step == 0)
		{
			if (ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0).ViewportSize.Y <= 0) return false;
			if (!Test->TestTrue(TEXT("Keyboard fixture uses the production native transcript"), List.IsValid())) { Cleanup(); return true; }
			PositionNativeWheelGeometryAtOffsetForTest(Page.ToSharedRef(), 16384.5f);
			FSlateApplication::Get().SetKeyboardFocus(List);
		}
		else if (Step == 1)
		{
			Before = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex);
			if (!Test->TestTrue(TEXT("Keyboard paging begins inside a high-index oversized row"), Before.bMarkerAvailable
				&& FMath::Abs(Before.MarkerPosition.Y + 16384.0) <= 1.5)) { Cleanup(); return true; }
			PageDistance = Before.ViewportSize.Y * 0.9;
			Route(EKeys::PageDown);
		}
		else if (Step == 2)
		{
			const auto After = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex);
			CheckMovement(TEXT("PageDown advances one viewport with reading overlap"), After, Before, -PageDistance);
			Route(EKeys::PageUp);
		}
		else if (Step == 3)
		{
			CheckMovement(TEXT("PageUp returns to the exact reader position"),
				ReadNativeWheelGeometryForTest(Page.ToSharedRef(), MarkerIndex), Before, 0.0);
			Route(EKeys::End);
		}
		else if (Step == 4)
		{
			Tail = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 65535);
			if (!Test->TestTrue(TEXT("End reaches the final pixel of an oversized last row"), Tail.bMarkerAvailable
				&& FMath::Abs(Tail.MarkerPosition.Y + Tail.MarkerSize.Y - Tail.ViewportSize.Y) <= 1.5)) { Cleanup(); return true; }
			Route(EKeys::PageUp); Route(EKeys::PageUp);
		}
		else if (Step == 5)
		{
			CheckMovement(TEXT("Same-frame PageUp repeats accumulate from the current tail"),
				ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 65535), Tail, PageDistance * 2.0);
			Route(EKeys::PageDown); Route(EKeys::PageDown);
		}
		else if (Step == 6)
		{
			CheckMovement(TEXT("Same-frame PageDown reversal returns to the exact tail"),
				ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 65535), Tail, 0.0);
			Route(EKeys::Home);
		}
		else if (Step == 7)
		{
			Top = ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0);
			Test->TestTrue(TEXT("Home reaches the transcript start"), Top.bMarkerAvailable && FMath::Abs(Top.MarkerPosition.Y) <= 1.5);
			Route(EKeys::PageUp);
		}
		else if (Step == 8)
		{
			CheckMovement(TEXT("PageUp clamps at the transcript start"),
				ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0), Top, 0.0);
			Test->TestTrue(TEXT("Transcript navigation keeps keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == List);
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			Route(EKeys::PageDown); Route(EKeys::Home);
		}
		else
		{
			CheckMovement(TEXT("Composer navigation does not page the transcript"),
				ReadNativeWheelGeometryForTest(Page.ToSharedRef(), 0), Top, 0.0);
			Test->TestEqual(TEXT("Keyboard reading and composer navigation preserve the draft"), Composer->GetText().ToString(), Draft);
			Test->TestTrue(TEXT("Composer keeps its keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Composer);
			Cleanup(); return true;
		}
		++Step; MarkChanged(); return false;
	}
private:
	void CheckMovement(const TCHAR* Label, const FNativeWheelGeometrySample& After,
		const FNativeWheelGeometrySample& Initial, double LogicalDistance)
	{
		const double PhysicalDistance = After.MarkerAbsolutePosition.Y - Initial.MarkerAbsolutePosition.Y;
		Test->TestTrue(Label, After.bMarkerAvailable && Initial.bMarkerAvailable
			&& FMath::Abs(PhysicalDistance - LogicalDistance * Initial.LayoutScale) <= 1.5);
		Test->TestTrue(TEXT("Keyboard paging preserves viewport geometry and bounded visible rows"),
			After.ViewportSize.Equals(Initial.ViewportSize, 0.01f) && After.ConstructedRows > 0 && After.ConstructedRows <= 8);
	}
	void Route(FKey Key)
	{
		Test->TestTrue(TEXT("Owned keyboard navigation is handled"), FSlateApplication::Get().ProcessKeyDownEvent(
			FKeyEvent(Key, FModifierKeysState(), 0, false, 0, 0)));
	}
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Cleanup()
	{
		if (!Window) return;
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Composer.Reset(); List.Reset(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	static constexpr int32 MarkerIndex = 16384;
	const FString Draft = TEXT("An unsent draft\nwith another line\nand a final line.");
	TSharedPtr<SWidget> Page, List;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FNativeWheelGeometrySample Before, Tail, Top;
	double Started = FPlatformTime::Seconds(), Changed = 0.0, PageDistance = 0.0;
	uint64 ChangedFrame = 0;
	int32 Step = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeKeyboardPagingTest, "NeoStack.NativeChat.KeyboardPagingRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeKeyboardPagingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Keyboard paging requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeKeyboardPagingCheck(this)); return true;
}
}
#endif
