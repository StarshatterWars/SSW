// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMatchedPreview.h"
#include "ACPSessionManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

// SListView positions rows from the cached size during its tick, so a changed
// streaming row must be measured explicitly. This drives real session appends
// through the panel and checks per frame that the tail stays pinned to the
// viewport bottom and the row above it only moves up.
namespace NeoStackNativeChat
{
namespace
{
class FStreamingStabilityCheck final : public IAutomationLatentCommand
{
public:
	explicit FStreamingStabilityCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Manager = FACPSessionManager::CreateWithoutStorageForTest(); TArray<FACPChatMessage> Messages;
		for (int32 I = 0; I < 21; ++I)
		{
			FACPChatMessage Message; Message.MessageId = FGuid(0x53545245, 0x414D4A49, 0, I + 1);
			Message.Role = I % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
			if (I == 20)
			{
				Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true; Block.bIsStreaming = true;
				Block.Text = TEXT("Streaming answer begins here.");
			}
			else Block.Text = FString::Printf(TEXT("Message %d. A settled row above the streaming tail.\n\nA second paragraph keeps several rows in the viewport."), I);
			Message.ContentBlocks.Add(MoveTemp(Block)); Messages.Add(MoveTemp(Message));
		}
		TailIndex = Messages.Num() - 1;
		Test->TestTrue(TEXT("Owned streaming corpus installed without storage"), Manager->SeedSessionForTest(Session, MoveTemp(Messages)));
		Manager->FlushMessageChangesForTest();
		FNativeMatchedPreviewContext Context; Context.Manager = Manager; Context.SessionId = Session; Context.bFollowLatest = true;
		Page = CreateMatchedPreview(Context);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Streaming tail stability test"))).ClientSize(FVector2D(760, 600))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FStreamingStabilityCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 30) { Test->AddError(TEXT("Streaming stability fixture exceeded 30 s")); Cleanup(); return true; }
		if (!IsMatchedPreviewSettled(Page.ToSharedRef()) || GFrameCounter <= ChangedFrame + 1) return false;
		const auto Sample = ReadMatchedScrollObservation(Page.ToSharedRef(), FString());
		if (Step == 0)
		{
			if (!Sample.bReady || !Sample.bTailAvailable || !Sample.bRangeEnd) return false;
			// Track the settled row nearest the tail: it may only move up.
			for (int32 I = 0; I < Sample.MarkerCount; ++I)
				if (!Sample.Markers[I].bTail && (TrackedY == 0 || Sample.Markers[I].Position.Y > TrackedY)) { Tracked = Sample.Markers[I].Id; TrackedY = Sample.Markers[I].Position.Y; }
			if (!Test->TestTrue(TEXT("A settled row sits above the streaming tail"), Tracked.MessageId.IsValid())) { Cleanup(); return true; }
			++Step; ChangedFrame = GFrameCounter; return false;
		}
		if (Step == 1)
		{
			// Every frame after a chunk: painted geometry from the frame in which
			// the chunk was published. The tail must already sit on the bottom.
			if (Sample.bReady && Sample.bTailAvailable)
			{
				++Observed;
				if (!Sample.bRangeEnd) ++TailOffBottom;
				for (int32 I = 0; I < Sample.MarkerCount; ++I)
					if (Sample.Markers[I].Id == Tracked)
					{
						if (Sample.Markers[I].Position.Y > TrackedY + MatchedWheelGeometryTolerance) ++MovedDown;
						TrackedY = Sample.Markers[I].Position.Y;
					}
			}
			if (Chunks < 60)
			{
				static const TCHAR* Words[] = {TEXT("Each chunk lands through the real session manager. "), TEXT("Wrapped prose grows the tail row by a line now and then.\n"),
					TEXT("Bounded blocks split into a new row past two thousand characters. "), TEXT("Follow-tail keeps the last pixel on the viewport bottom. ")};
				Manager->AppendStreamingText(Session, TailIndex, EACPContentBlockType::Text, Words[Chunks % 4]);
				Manager->FlushMessageChangesForTest(); ++Chunks; ChangedFrame = GFrameCounter; return false;
			}
			if (GFrameCounter <= ChangedFrame + 3) return false;
			Test->AddInfo(FString::Printf(TEXT("Streaming stability: chunks=%d observed=%d tailOffBottom=%d movedDown=%d"), Chunks, Observed, TailOffBottom, MovedDown));
			Test->TestTrue(TEXT("Streaming observations were painted"), Observed >= 40);
			Test->TestTrue(TEXT("The streaming tail never overflows the viewport for a frame"), TailOffBottom <= 1);
			Test->TestEqual(TEXT("The settled row above the tail never moves down"), MovedDown, 0);
			Test->TestTrue(TEXT("The chunks reached the real text"), InspectMatchedPreview(Page.ToSharedRef()).Messages.Last().Parts[0].Source.Contains(TEXT("two thousand characters")));
			Cleanup(); return true;
		}
		return false;
	}
private:
	void Cleanup()
	{
		if (bClosed) return; bClosed = true;
		if (Page) StopMatchedPreview(Page.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); Window.Reset(); }
		Page.Reset();
		if (auto Focus = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	const FString Session = TEXT("native-streaming-stability-fixture");
	TSharedPtr<SWidget> Page; TSharedPtr<SWindow> Window; TWeakPtr<SWidget> PreviousFocus;
	FTranscriptBlockId Tracked; double TrackedY = 0;
	int32 Step = 0, Chunks = 0, Observed = 0, TailOffBottom = 0, MovedDown = 0, TailIndex = 0;
	uint64 ChangedFrame = 0; double Started = FPlatformTime::Seconds(); bool bClosed = false;
};
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStreamingStabilityRenderingTest, "NeoStack.NativeChat.StreamingTailStabilityRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeStreamingStabilityRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::FStreamingStabilityCheck(this));
	return true;
}
#endif
