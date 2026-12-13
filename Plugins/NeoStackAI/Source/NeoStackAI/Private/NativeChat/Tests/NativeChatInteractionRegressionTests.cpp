// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"

namespace
{
TSharedPtr<SWidget> FindInteractionWidget(const TSharedRef<SWidget>& Widget, FName Tag, const FString& Type = FString())
{
	if ((!Tag.IsNone() && Widget->GetTag() == Tag) || (!Type.IsEmpty() && Widget->GetTypeAsString() == Type)) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindInteractionWidget(Children->GetChildAt(Index), Tag, Type)) return Found;
	return nullptr;
}
TSharedPtr<SMultiLineEditableText> FindInteractionText(const TSharedRef<SWidget>& Widget, const FString& Prefix)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeMessageText"))
	{
		auto Text = StaticCastSharedRef<SMultiLineEditableText>(Widget);
		if (Text->GetText().ToString().StartsWith(Prefix)) return Text;
	}
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindInteractionText(Children->GetChildAt(Index), Prefix)) return Found;
	return nullptr;
}

class FNativeSelectionFollowCheck : public IAutomationLatentCommand
{
public:
	FNativeSelectionFollowCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget) {}
	virtual bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Changed < (Step == 0 ? 0.5 : 0.2)) return false;
		if (Step == 0)
		{
			const auto Transcript = FindInteractionWidget(Widget, TEXT("NativeChat.Transcript"));
			if (!Test->TestTrue(TEXT("The follow fixture has a transcript"), Transcript.IsValid())) return Finish();
			Selected = FindInteractionText(Transcript.ToSharedRef(), TEXT("Message 1"));
			Tail = FindInteractionText(Transcript.ToSharedRef(), TEXT("This is local demonstration"));
			if (!Test->TestTrue(TEXT("Both distinct messages are visible before streaming"), Selected.IsValid() && Tail.IsValid())) return Finish();
			Test->TestTrue(TEXT("The short conversation begins at its tail"), NeoStackNativeChat::IsFollowingLatestForTest(Widget));
			Test->TestTrue(TEXT("Both messages fit before selection"), NeoStackNativeChat::DistanceToTailForTest(Widget) < 0.001);
			FSlateApplication::Get().SetKeyboardFocus(Selected); Selected->SelectAllText();
			Original = Selected->GetText().ToString(); TailBefore = Tail->GetText().ToString();
			Offset = NeoStackNativeChat::ScrollOffsetForTest(Widget); Position = Selected->GetCachedGeometry().GetAbsolutePosition();
			// No selection callback is invoked manually: FlushMessages must observe
			// selection before a new total advances the retained history window.
			NeoStackNativeChat::AppendDemoMessageForTest(Widget);
			Test->TestFalse(TEXT("Selection pauses follow before processing a new message"), NeoStackNativeChat::IsFollowingLatestForTest(Widget));
			Test->TestEqual(TEXT("A new message does not move the selected history window"), NeoStackNativeChat::RetainedMessagesForTest(Widget), 2);
			for (int32 Index = 0; Index < 12; ++Index) NeoStackNativeChat::AppendVisibleMessageForTest(Widget, Tail.ToSharedRef());
			++Step; Changed = Now; return false;
		}
		if (Step == 1)
		{
			Test->TestTrue(TEXT("A different message continues receiving stream text"), Tail->GetText().ToString().Len() > TailBefore.Len());
			Test->TestTrue(TEXT("An earlier unchanged message retains its widget and selection"), FindInteractionText(Widget, TEXT("Message 1")) == Selected && Selected->HasKeyboardFocus() && Selected->AnyTextSelected());
			Test->TestEqual(TEXT("Streaming another message leaves the selected text unchanged"), Selected->GetText().ToString(), Original);
			Test->TestTrue(TEXT("Streaming another message preserves the scroll anchor"), FMath::IsNearlyEqual(NeoStackNativeChat::ScrollOffsetForTest(Widget), Offset, 0.01));
			Test->TestTrue(TEXT("The selected message stays at the same rendered position"), Selected->GetCachedGeometry().GetAbsolutePosition().Equals(Position, 0.5f));
			NeoStackNativeChat::AppendVisibleMessageForTest(Widget, Selected.ToSharedRef());
			Test->TestEqual(TEXT("An update to selected text waits for deselection"), Selected->GetText().ToString(), Original);
			++Step; Changed = Now; return false;
		}
		if (Step == 2)
		{
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			++Step; Changed = Now; return false;
		}
		if (Step == 3)
		{
			Test->TestFalse(TEXT("The real key event releases selection"), Selected->AnyTextSelected());
			Test->TestTrue(TEXT("Deferred text appears after deselection without another provider event"), Selected->GetText().ToString().Len() > Original.Len());
			Test->TestFalse(TEXT("Finishing selection does not unexpectedly resume tail follow"), NeoStackNativeChat::IsFollowingLatestForTest(Widget));
			Selected->SelectAllText(); Original = Selected->GetText().ToString();
			NeoStackNativeChat::ResetTranscriptForTest(Widget);
			Test->TestTrue(TEXT("A small full snapshot keeps the selected widget immediately"), FindInteractionText(Widget, TEXT("Message 1")) == Selected && Selected->AnyTextSelected());
			++Step; Changed = Now; return false;
		}
		if (Step == 4)
		{
			if (!NeoStackNativeChat::IsTranscriptStagedForTest(Widget) && Now - Changed < 5.0) return false;
			Test->TestTrue(TEXT("The small replacement finishes preparing while selection is held"), NeoStackNativeChat::IsTranscriptStagedForTest(Widget));
			Test->TestTrue(TEXT("Ready replacement keeps the old widget and selection"), FindInteractionText(Widget, TEXT("Message 1")) == Selected && Selected->HasKeyboardFocus() && Selected->AnyTextSelected());
			Test->TestEqual(TEXT("Snapshot replacement does not overwrite selected text"), Selected->GetText().ToString(), Original);
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			++Step; Changed = Now; return false;
		}
		if (NeoStackNativeChat::IsTranscriptStagedForTest(Widget) && Now - Changed < 5.0) return false;
		Test->TestFalse(TEXT("Releasing selection publishes without another provider event"), NeoStackNativeChat::IsTranscriptStagedForTest(Widget));
		const auto Replacement = FindInteractionText(Widget, TEXT("Message 1"));
		Test->TestTrue(TEXT("The actual replacement text appears after selection ends"), Replacement.IsValid() && Replacement->GetText().ToString() != Original);
		Test->TestFalse(TEXT("Snapshot publication keeps reader-controlled follow"), NeoStackNativeChat::IsFollowingLatestForTest(Widget));
		return Finish();
	}
private:
	bool Finish()
	{
		Selected.Reset(); Tail.Reset(); NeoStackNativeChat::ShutdownForTest(Widget);
		Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedPtr<SMultiLineEditableText> Selected, Tail;
	FString Original, TailBefore;
	FVector2D Position;
	double Offset = 0, Changed = FPlatformTime::Seconds();
	int32 Step = 0;
};

class FNativeInteractionCheck : public IAutomationLatentCommand
{
public:
	FNativeInteractionCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget, FACPChatMessage InMessage)
		: Test(InTest), Window(InWindow), Widget(InWidget), Message(MoveTemp(InMessage)) {}
	virtual bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Changed < (Step == 0 ? 0.5 : 0.15)) return false;
		if (Step == 0)
		{
			Transcript = FindInteractionWidget(Widget, TEXT("NativeChat.Transcript"));
			if (!Test->TestTrue(TEXT("The fixture has a rendered transcript"), Transcript.IsValid())) return Finish();
			Position = Transcript->GetCachedGeometry().GetAbsolutePosition(); Size = Transcript->GetCachedGeometry().GetAbsoluteSize();
		}
		if (Step > 0 && Step <= 6)
		{
			Test->TestTrue(TEXT("Status updates do not move the transcript"), Transcript->GetCachedGeometry().GetAbsolutePosition().Equals(Position, 0.5f));
			Test->TestTrue(TEXT("Status updates do not resize the transcript"), Transcript->GetCachedGeometry().GetAbsoluteSize().Equals(Size, 0.5f));
		}
		if (Step < 6)
		{
			const TCHAR* States[] = {TEXT(""), TEXT("Working"), TEXT("A provider failed\nRetry after reconnecting"), TEXT(""), TEXT("Preparing attachments"), TEXT("Waiting for your response")};
			NeoStackNativeChat::SetChatStatusForTest(Widget, FText::FromString(States[Step]));
			const auto StatusText = FindInteractionWidget(Widget, TEXT("NativeChat.Status"));
			if (Test->TestTrue(TEXT("The status notice has a rendered label"), StatusText.IsValid()))
				Test->TestEqual(TEXT("A notice updates the visible text attribute before another Tick"),
					StaticCastSharedPtr<STextBlock>(StatusText)->GetText().ToString(), FString(States[Step]).Replace(TEXT("\n"), TEXT(" ")));
			++Step; Changed = Now; return false;
		}
		if (Step == 6)
		{
			const auto TextWidget = FindInteractionWidget(Transcript.ToSharedRef(), NAME_None, TEXT("SNativeMessageText"));
			if (!Test->TestTrue(TEXT("Partial table begins as selectable text"), TextWidget.IsValid())) return Finish();
			Text = StaticCastSharedPtr<SMultiLineEditableText>(TextWidget);
			FSlateApplication::Get().SetKeyboardFocus(Text); Text->SelectAllText();
			Test->TestTrue(TEXT("The partial table owns a real focused selection"), Text->HasKeyboardFocus() && Text->AnyTextSelected());
			Message.ContentBlocks[0].Text += TEXT("\n| --- | --- |\n| First | Complete |\n");
			NeoStackNativeChat::SetTranscriptMessageForTest(Widget, Message);
			Test->TestTrue(TEXT("Rich conversion is deferred while its source is selected"), NeoStackNativeChat::HasDeferredPresentationForTest(Widget));
			++Step; Changed = Now; return false;
		}
		if (Step == 7)
		{
			Test->TestTrue(TEXT("Streaming structure change retains the selected widget"), FindInteractionWidget(Transcript.ToSharedRef(), NAME_None, TEXT("SNativeMessageText")) == Text);
			Test->TestTrue(TEXT("The original selection survives subsequent frames"), Text->HasKeyboardFocus() && Text->AnyTextSelected());
			const FModifierKeysState Modifiers;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Right, Modifiers, 0, false, 0, 0));
			++Step; Changed = Now; return false;
		}
		Test->TestFalse(TEXT("Releasing selection drains the deferred projection"), NeoStackNativeChat::HasDeferredPresentationForTest(Widget));
		Test->TestTrue(TEXT("The completed table appears without another provider event"), FindInteractionWidget(Transcript.ToSharedRef(), TEXT("NativeChat.TableCell")).IsValid());
		return Finish();
	}
private:
	bool Finish()
	{
		Text.Reset(); Transcript.Reset();
		NeoStackNativeChat::ShutdownForTest(Widget); Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window); return true;
	}
	FAutomationTestBase* Test;
	TSharedRef<SWindow> Window;
	TSharedRef<SWidget> Widget;
	TSharedPtr<SWidget> Transcript;
	TSharedPtr<SMultiLineEditableText> Text;
	FACPChatMessage Message;
	FVector2D Position, Size;
	int32 Step = 0;
	double Changed = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSelectionFollowTest, "NeoStack.NativeChat.SelectionPausesOtherMessageFollow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSelectionFollowTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Widget = NeoStackNativeChat::CreateSelectionFollowForTest();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native selection follow test"))).ClientSize(FVector2D(920, 640))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeSelectionFollowCheck(this, Window, Widget));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeInteractionRegressionTest, "NeoStack.NativeChat.SelectionAndStatusStability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeInteractionRegressionTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	auto Widget = NeoStackNativeChat::CreateShowcaseForTest();
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Text; Text.Text = TEXT("| Name | Value |"); Message.ContentBlocks.Add(Text);
	NeoStackNativeChat::SetTranscriptMessageForTest(Widget, Message);
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("Native selection and status test"))).ClientSize(FVector2D(920, 640))[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeInteractionCheck(this, Window, Widget, Message));
	return true;
}
#endif
