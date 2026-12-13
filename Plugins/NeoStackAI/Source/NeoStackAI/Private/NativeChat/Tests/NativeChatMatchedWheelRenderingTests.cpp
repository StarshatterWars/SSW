// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMatchedPreview.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

namespace NeoStackNativeChat
{
namespace
{
class FMatchedWheelRenderedCheck final : public IAutomationLatentCommand
{
public:
	explicit FMatchedWheelRenderedCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Manager = FACPSessionManager::CreateWithoutStorageForTest(); TArray<FACPChatMessage> Messages;
		for (int32 I = 0; I < 60; ++I)
		{
			FACPChatMessage Message; Message.MessageId = FGuid(0x57484545, 0x4C4F574E, 0, I + 1);
			Message.Role = I % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User; Message.bIsStreaming = false;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.bIsStreaming = false;
			Block.Text = FString::Printf(TEXT("Message %d. Actual native row geometry supplies this wheel marker.\n\nA second paragraph gives the viewport several stable independently identified rows."), I);
			Message.ContentBlocks.Add(MoveTemp(Block)); Messages.Add(MoveTemp(Message));
		}
		Test->TestTrue(TEXT("Owned wheel corpus installed without storage"), Manager->SeedSessionForTest(Session, MoveTemp(Messages)));
		Manager->FlushMessageChangesForTest(); FNativeMatchedPreviewContext Context; Context.Manager = Manager; Context.SessionId = Session;
		Page = CreateMatchedPreview(Context); Window = SNew(SWindow).Title(FText::FromString(TEXT("Matched native wheel observation test")))
			.ClientSize(FVector2D(760, 600))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FMatchedWheelRenderedCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 20) { Test->AddError(TEXT("Owned matched wheel fixture exceeded 20 s")); Cleanup(); return true; }
		if (!IsMatchedPreviewSettled(Page.ToSharedRef()) || GFrameCounter <= ChangedFrame + 1) return false;
		if (Step == 0)
		{
			FSlateApplication::Get().SetKeyboardFocus(GetMatchedComposer(Page.ToSharedRef()));
			for (const TCHAR C : Draft)
				Test->TestTrue(TEXT("Untimed draft routes through real input"), FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C, FModifierKeysState(), 0, false)));
			++Step; ChangedFrame = GFrameCounter; return false;
		}
		if (Step == 1 && !bPositioned)
		{
			const auto Sample = ReadMatchedScrollObservation(Page.ToSharedRef(), Draft);
			if (!Test->TestTrue(TEXT("Initial native content tail exists before normalization"), Sample.bReady && Sample.bTailAvailable && Sample.bAtTail)) { Cleanup(); return true; }
			const FVector2D P = Sample.ViewportPosition + Sample.ViewportSize * FVector2D(0.4, 0.5);
			const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(P, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			if (!Test->TestTrue(TEXT("Untimed down notch hits the owned native fixture"), Path.IsValid() && Path.ContainsWidget(Page.Get()))) { Cleanup(); return true; }
			const FPointerEvent Down(0, P, P, TSet<FKey>(), FKey(), -1.f, FModifierKeysState());
			const bool bHandled = FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Down, nullptr);
			Test->AddInfo(FString::Printf(TEXT("Untimed native edge notch handled=%s; actual tail admission follows normal settle"), bHandled ? TEXT("true") : TEXT("false")));
			bPositioned = true; ChangedFrame = GFrameCounter; return false;
		}
		if (Step == 1)
		{
			const auto Counters = ReadMatchedPreviewCounters(Page.ToSharedRef());
			Before = ReadMatchedScrollObservation(Page.ToSharedRef(), Draft);
			const auto AfterCounters = ReadMatchedPreviewCounters(Page.ToSharedRef());
			Test->TestEqual(TEXT("Compact observation never materializes source"), AfterCounters.Document.TextMaterializations, Counters.Document.TextMaterializations);
			Test->TestEqual(TEXT("Compact observation never visits source blocks"), AfterCounters.Presentation.BodyBlockVisits, Counters.Presentation.BodyBlockVisits);
			if (!Test->TestTrue(TEXT("Actual native markers and unchanged focused draft admitted"), Before.bReady && Before.bFocused && Before.bDraftMatches && Before.bSelectionEmpty
				&& Before.MarkerCount > 0 && Before.MarkerCount <= MatchedWheelMaxMarkers && Before.bTailAvailable && Before.bAtTail))
			{ Cleanup(); return true; }
			const auto WrongDraft = ReadMatchedScrollObservation(Page.ToSharedRef(), TEXT("different"));
			Test->TestFalse(TEXT("Compact draft equality is exact"), WrongDraft.bDraftMatches);
			const FVector2D P = Before.ViewportPosition + Before.ViewportSize * FVector2D(0.4, 0.5);
			const auto Path = FSlateApplication::Get().LocateWindowUnderMouse(P, FSlateApplication::Get().GetInteractiveTopLevelWindows());
			if (!Test->TestTrue(TEXT("Pointer hit belongs to the actual native fixture"), Path.IsValid() && Path.ContainsWidget(Page.Get()))) { Cleanup(); return true; }
			const FPointerEvent Event(0, P, P, TSet<FKey>(), FKey(), 1.f, FModifierKeysState());
			if (!Test->TestTrue(TEXT("Actual wheel routes through Slate"), FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(Event, nullptr))) { Cleanup(); return true; }
			++Step; ChangedFrame = GFrameCounter; return false;
		}
		const auto After = ReadMatchedScrollObservation(Page.ToSharedRef(), Draft); double PhysicalY = 0; FString Error;
		if (Test->TestTrue(TEXT("Real constructed row identities bridge the wheel"), BridgeMatchedWheel(Before, After, PhysicalY, Error)))
			Test->TestTrue(TEXT("Physical native marker moved 96 Slate units at the actual scale"), FMath::Abs(PhysicalY - 96.0 * Before.Scale) <= 1.5 * Before.Scale);
		Test->TestTrue(TEXT("Wheel preserves focused exact draft and empty selection"), After.bFocused && After.bDraftMatches && After.bSelectionEmpty);
		StopMatchedPreview(Page.ToSharedRef()); const auto Stopped = ReadMatchedScrollObservation(Page.ToSharedRef(), Draft);
		Test->TestFalse(TEXT("Stopped observer cannot expose stale success"), Stopped.bReady);
		Test->TestEqual(TEXT("Stopped observer owns no retained markers"), Stopped.MarkerCount, 0);
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		StopMatchedPreview(Page.ToSharedRef()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Page.Reset(); Window.Reset(); Manager.Reset();
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	FMatchedWheelObservation Before;
	FString Session = TEXT("owned-matched-wheel-render"), Draft = TEXT("still a draft");
	bool bPositioned = false;
	double Started = FPlatformTime::Seconds(); uint64 ChangedFrame = 0; int32 Step = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedWheelRenderedTest, "NeoStack.NativeChat.MatchedWheelRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeMatchedWheelRenderedTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false; ADD_LATENT_AUTOMATION_COMMAND(FMatchedWheelRenderedCheck(this)); return true; }
}
#endif
