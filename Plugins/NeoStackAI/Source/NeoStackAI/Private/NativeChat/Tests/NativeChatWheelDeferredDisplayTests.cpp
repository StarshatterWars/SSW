// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SMultiLineEditableText> FindDeferredWheelText(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeMessageText"))
	{
		const auto Text = StaticCastSharedRef<SMultiLineEditableText>(Widget);
		if (Text->GetText().ToString().StartsWith(TEXT("Deferred wheel body"))) return Text;
	}
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindDeferredWheelText(Children->GetChildAt(Index))) return Found;
	return nullptr;
}
class FNativeWheelDeferredDisplayCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeWheelDeferredDisplayCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Page = CreateIncrementalSelectionForTest();
		FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
		FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.bIsStreaming = true;
		Part.Text = TEXT("Deferred wheel body");
		for (int32 Index = 0; Index < 40; ++Index) Part.Text += FString::Printf(TEXT("\nRetained line %02d"), Index);
		Message.ContentBlocks.Add(Part); SetTranscriptMessageForTest(Page.ToSharedRef(), Message);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native deferred displayed geometry"))).ClientSize(FVector2D(620, 660))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); MarkChanged();
	}
	~FNativeWheelDeferredDisplayCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15.0)
		{ Test->AddError(FString::Printf(TEXT("Deferred wheel display exceeded deadline at step%d"), Step)); Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Changed < 0.2 || GFrameCounter < ChangedFrame + 2) return false;
		if (Step == 0)
		{
			Text = FindDeferredWheelText(Page.ToSharedRef());
			if (!Text || Text->GetCachedGeometry().GetLocalSize().Y <= 0) return false;
			const auto Initial = ReadWheelDisplayedStateForTest(Page.ToSharedRef());
			if (!Initial.bHasCurrentTailBound) return false;
			FSlateApplication::Get().SetKeyboardFocus(Text); Text->SelectAllText();
			Original = Text->GetText().ToString(); OriginalHeight = Text->GetCachedGeometry().GetLocalSize().Y;
			Rows = Initial.RowCount;
			Test->TestTrue(TEXT("Actual native body holds keyboard focus and selection"), Text->HasKeyboardFocus() && Text->AnyTextSelected());
			for (int32 Index = 0; Index < 16; ++Index) Suffix += FString::Printf(TEXT("\nDeferred addition %02d"), Index);
			if (!Test->TestTrue(TEXT("Real document and projection accept bounded append"), AppendProjectedMessageForTest(Page.ToSharedRef(), Text.ToSharedRef(), Suffix)))
			{ Cleanup(); return true; }
			const auto ChangedState = ReadWheelDisplayedStateForTest(Page.ToSharedRef());
			bool Valid = Test->TestEqual(TEXT("Append keeps the same actual projected row count"), ChangedState.RowCount, Rows);
			Valid &= Test->TestFalse(TEXT("Same-row text release is not a deferred structural rebuild"), HasDeferredPresentationForTest(Page.ToSharedRef()));
			Valid &= Test->TestEqual(TEXT("Selection keeps exact old displayed body"), Text->GetText().ToString(), Original);
			Valid &= Test->TestTrue(TEXT("Canonical presentation revision already advanced"), ChangedState.PresentationRevision > Initial.PresentationRevision);
			if (!Valid) { Cleanup(); return true; }
			// Exercise the existing list's normal layout while its selected native
			// text still displays the old value. No extra projection or fake stamp.
			RequestWheelLayoutForTest(Page.ToSharedRef()); ++Step; MarkChanged(); return false;
		}
		if (Step == 1)
		{
			const auto Held = ReadWheelDisplayedStateForTest(Page.ToSharedRef());
			bool Valid = Test->TestTrue(TEXT("Normal generation captured old displayed height under newer canonical revision"), Held.bHasCurrentTailBound);
			Valid &= Test->TestTrue(TEXT("Same native text widget and real selection survived generation"), Text == FindDeferredWheelText(Page.ToSharedRef()) && Text->HasKeyboardFocus() && Text->AnyTextSelected());
			Valid &= Test->TestEqual(TEXT("Selected layout still displays old source"), Text->GetText().ToString(), Original);
			Valid &= Test->TestTrue(TEXT("Selected layout retained its old actual height"), FMath::Abs(Text->GetCachedGeometry().GetLocalSize().Y - OriginalHeight) <= 1.5);
			if (!Valid) { Cleanup(); return true; }
			const uint64 Frame = GFrameCounter;
			// Release the actual focused selection with a real Slate key event.
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			RefreshVisibleTextForTest(Page.ToSharedRef());
			const auto Released = ReadWheelDisplayedStateForTest(Page.ToSharedRef());
			Test->TestFalse(TEXT("Real key releases selected text"), Text->AnyTextSelected());
			Test->TestEqual(TEXT("Deferred SetText publishes the actual complete append"), Text->GetText().ToString(), Original + Suffix);
			Test->TestEqual(TEXT("Selection release does not need another canonical projection"), Released.PresentationRevision, Held.PresentationRevision);
			Test->TestTrue(TEXT("Actual displayed publication advances its independent revision"), Released.DisplayedRevision > Held.DisplayedRevision);
			Test->TestFalse(TEXT("Old-height tail bound invalid immediately after SetText"), Released.bHasCurrentTailBound);
			Test->TestEqual(TEXT("Invalidation occurs before another Slate frame"), GFrameCounter, Frame);
			ReleasedRevision = Released.DisplayedRevision;
			++Step; MarkChanged(); return false;
		}
		const auto Settled = ReadWheelDisplayedStateForTest(Page.ToSharedRef());
		Test->TestTrue(TEXT("Next ordinary layout captures the new tail bound"), Settled.bHasCurrentTailBound);
		Test->TestEqual(TEXT("No repeated publications while displayed content is unchanged"), Settled.DisplayedRevision, ReleasedRevision);
		Test->TestEqual(TEXT("Source row count remains unchanged after visible release"), Settled.RowCount, Rows);
		Test->TestTrue(TEXT("Actual retained body layout grows after deferred publication"), Text->GetCachedGeometry().GetLocalSize().Y > OriginalHeight + 20.0);
		Test->TestFalse(TEXT("Releasing selection leaves follow disabled"), IsFollowingLatestForTest(Page.ToSharedRef()));
		Test->AddInfo(FString::Printf(TEXT("WheelDeferredDisplay rows=%d oldHeight=%.3f newHeight=%.3f displayedRevision=%llu"), Rows, OriginalHeight, double(Text->GetCachedGeometry().GetLocalSize().Y), ReleasedRevision));
		Cleanup(); return true;
	}
private:
	void MarkChanged() { Changed = FPlatformTime::Seconds(); ChangedFrame = GFrameCounter; }
	void Cleanup()
	{
		if (!Window) return;
		Text.Reset(); ShutdownForTest(Page.ToSharedRef());
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Page.Reset(); Window.Reset();
		if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TSharedPtr<SMultiLineEditableText> Text;
	TWeakPtr<SWidget> PreviousFocus;
	FString Original, Suffix;
	double OriginalHeight = 0, Started = FPlatformTime::Seconds(), Changed = 0;
	uint64 ChangedFrame = 0, ReleasedRevision = 0;
	int32 Step = 0, Rows = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWheelDeferredDisplayTest, "NeoStack.NativeChat.WheelDeferredDisplayRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeWheelDeferredDisplayTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("Deferred display test requires rendered Slate")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeWheelDeferredDisplayCheck(this)); return true;
}
}
#endif
