// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatPresentation.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"

namespace
{
TSharedPtr<SWidget> FindAppendWidget(const TSharedRef<SWidget>& Widget, FName Tag, const FString& Prefix = FString())
{
	if (!Tag.IsNone() && Widget->GetTag() == Tag) return Widget;
	if (!Prefix.IsEmpty() && Widget->GetTypeAsString() == TEXT("SNativeMessageText")
		&& StaticCastSharedRef<SMultiLineEditableText>(Widget)->GetText().ToString().StartsWith(Prefix)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindAppendWidget(Children->GetChildAt(Index), Tag, Prefix)) return Found;
	return nullptr;
}
class FNativeAppendSelectionCheck : public IAutomationLatentCommand
{
public:
	FNativeAppendSelectionCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget) {}
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Changed < (Step == 0 ? 0.5 : 0.2)) return false;
		if (Step == 0)
		{
			const auto EarlierWidget = FindAppendWidget(Widget, NAME_None, TEXT("Message 1"));
			const auto TailWidget = FindAppendWidget(Widget, NAME_None, TEXT("This is local demonstration"));
			if (!Test->TestTrue(TEXT("Both messages are rendered before the append"), EarlierWidget.IsValid() && TailWidget.IsValid())) return Finish();
			Earlier = StaticCastSharedPtr<SMultiLineEditableText>(EarlierWidget); Tail = StaticCastSharedPtr<SMultiLineEditableText>(TailWidget);
			FSlateApplication::Get().SetKeyboardFocus(Earlier); Earlier->SelectAllText();
			Original = Earlier->GetText().ToString(); TailBefore = Tail->GetText().ToString();
			Position = Earlier->GetCachedGeometry().GetAbsolutePosition(); Offset = NeoStackNativeChat::ScrollOffsetForTest(Widget);
			Before = NeoStackNativeChat::PresentationStatsForTest(Widget);
			for (int32 Index = 0; Index < 8; ++Index)
				Test->TestTrue(TEXT("A different visible message accepts a document append"),
					NeoStackNativeChat::AppendProjectedMessageForTest(Widget, Tail.ToSharedRef(), TEXT(" small live delta")));
			++Step; Changed = Now; return false;
		}
		if (Step == 1)
		{
			const auto After = NeoStackNativeChat::PresentationStatsForTest(Widget);
			Test->TestEqual(TEXT("All eight tail appends use incremental projection while earlier text is selected"), After.AcceptedAppends - Before.AcceptedAppends, uint64(8));
			Test->TestEqual(TEXT("Streaming a different message does not rebuild the full presentation"), After.Rebuilds, Before.Rebuilds);
			Test->TestTrue(TEXT("The exact earlier widget and its selection survive"), FindAppendWidget(Widget, NAME_None, TEXT("Message 1")) == Earlier && Earlier->HasKeyboardFocus() && Earlier->AnyTextSelected());
			Test->TestEqual(TEXT("Selected earlier text is unchanged"), Earlier->GetText().ToString(), Original);
			Test->TestTrue(TEXT("The tail's existing text widget receives the appended content"), Tail->GetText().ToString().Len() > TailBefore.Len());
			Test->TestTrue(TEXT("The earlier selection retains its scroll anchor"), FMath::IsNearlyEqual(NeoStackNativeChat::ScrollOffsetForTest(Widget), Offset, 0.01));
			Test->TestTrue(TEXT("The earlier selection retains its rendered position"), Earlier->GetCachedGeometry().GetAbsolutePosition().Equals(Position, 0.5f));
			FSlateApplication::Get().SetKeyboardFocus(Tail); Tail->SelectAllText(); TailBefore = Tail->GetText().ToString();
			Before = After;
			Test->TestTrue(TEXT("The selected message still accepts canonical input"), NeoStackNativeChat::AppendProjectedMessageForTest(Widget, Tail.ToSharedRef(), TEXT("\n\n| Name | Value |\n| --- | --- |\n| first | complete |\n")));
			Test->TestTrue(TEXT("A selected-message structural change enters the existing deferred path"), NeoStackNativeChat::HasDeferredPresentationForTest(Widget));
			Test->TestEqual(TEXT("The selected message cannot use the unsafe incremental path"), NeoStackNativeChat::PresentationStatsForTest(Widget).AcceptedAppends, Before.AcceptedAppends);
			++Step; Changed = Now; return false;
		}
		if (Step == 2)
		{
			Test->TestTrue(TEXT("Deferred conversion preserves its focused selected text widget"), Tail->HasKeyboardFocus() && Tail->AnyTextSelected());
			Test->TestEqual(TEXT("Selected text is not replaced before deselection"), Tail->GetText().ToString(), TailBefore);
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			++Step; Changed = Now; return false;
		}
		Test->TestFalse(TEXT("Deselecting drains the pending structure without another provider event"), NeoStackNativeChat::HasDeferredPresentationForTest(Widget));
		Test->TestTrue(TEXT("The new table is rendered after deselection"), FindAppendWidget(Widget, TEXT("NativeChat.TableCell")).IsValid());
		Test->TestFalse(TEXT("Selection release does not resume automatic follow"), NeoStackNativeChat::IsFollowingLatestForTest(Widget));
		return Finish();
	}
private:
	bool Finish()
	{
		Earlier.Reset(); Tail.Reset(); NeoStackNativeChat::ShutdownForTest(Widget);
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedPtr<SMultiLineEditableText> Earlier, Tail;
	NeoStackNativeChat::FTranscriptPresentationStats Before;
	FString Original, TailBefore;
	FVector2D Position;
	double Offset = 0, Changed = FPlatformTime::Seconds();
	int32 Step = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatPresentationAppendRenderingTest,
	"NeoStack.NativeChat.IncrementalAppendSelectionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatPresentationAppendRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Widget = NeoStackNativeChat::CreateIncrementalSelectionForTest();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Incremental append selection test"))).ClientSize(FVector2D(920, 780))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeAppendSelectionCheck(this, Window, Widget));
	return true;
}
#endif
