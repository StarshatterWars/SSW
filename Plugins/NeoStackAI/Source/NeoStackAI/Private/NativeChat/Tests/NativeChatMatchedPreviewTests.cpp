// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ACPSessionManager.h"
#include "NativeChat/NativeChatMatchedPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> FindMatchedTag(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindMatchedTag(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}

class FMatchedPreviewCheck final : public IAutomationLatentCommand
{
public:
	explicit FMatchedPreviewCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Manager = FACPSessionManager::CreateWithoutStorageForTest();
		TArray<FACPChatMessage> Messages;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FACPChatMessage Message;
			Message.MessageId = FGuid(0x4D415443, 0x48454400, 0, Index + 1);
			Message.Role = Index == 0 ? EACPMessageRole::User : EACPMessageRole::Assistant;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
			Block.Text = Index == 0 ? TEXT("Shared fixture question") : Initial;
			Block.bIsStreaming = false; Message.bIsStreaming = false;
			Message.ContentBlocks.Add(MoveTemp(Block)); Messages.Add(MoveTemp(Message));
		}
		Test->TestTrue(TEXT("Own storage-free session admitted"), Manager->SeedSessionForTest(SessionId, MoveTemp(Messages)));
		Manager->FlushMessageChangesForTest();
		FNativeMatchedPreviewContext Context; Context.Manager = Manager; Context.SessionId = SessionId;
		Page = CreateMatchedPreview(Context);
		Test->TestFalse(TEXT("Queued first snapshot is not already settled"), IsMatchedPreviewSettled(Page.ToSharedRef()));
		Test->TestFalse(TEXT("Production settings/header was never constructed"), FindMatchedTag(Page.ToSharedRef(), "NativeChat.Header").IsValid());
		Test->TestFalse(TEXT("Real history sidebar was never constructed"), FindMatchedTag(Page.ToSharedRef(), "NativeChat.History").IsValid());
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Isolated native matched preview test")))
			.ClientSize(FVector2D(760, 600))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FMatchedPreviewCheck() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Started > 15)
		{ Test->AddError(TEXT("Matched native fixture exceeded finite deadline")); Cleanup(); return true; }
		if (!IsMatchedPreviewSettled(Page.ToSharedRef())) return false;
		if (Step == 0)
		{
			const auto InitialView = InspectMatchedPreview(Page.ToSharedRef());
			if (InitialView.TranscriptSize.X <= 0 || InitialView.ComposerSize.X <= 0) return false;
			Test->TestEqual(TEXT("Only the two owned messages are installed"), InitialView.Messages.Num(), 2);
			if (InitialView.Messages.Num() != 2) { Cleanup(); return true; }
			Test->TestEqual(TEXT("Initial answer has one source part"), InitialView.Messages.Last().Parts.Num(), 1);
			if (InitialView.Messages.Last().Parts.Num() != 1) { Cleanup(); return true; }
			Test->TestEqual(TEXT("Stable final ID survives worker publication"), InitialView.Messages.Last().Id, FGuid(0x4D415443, 0x48454400, 0, 2));
			Test->TestEqual(TEXT("Initial final source is exact"), InitialView.Messages.Last().Parts[0].Source, Initial);
			const auto Send = FindMatchedTag(Page.ToSharedRef(), "NativeChat.Send");
			Test->TestTrue(TEXT("Send exists but cannot dispatch to a provider"), Send && !Send->IsEnabled());
			Test->TestFalse(TEXT("Composer has no toolbar-covering tooltip"), GetMatchedComposer(Page.ToSharedRef())->GetToolTip().IsValid());
			FSlateApplication::Get().SetKeyboardFocus(GetMatchedComposer(Page.ToSharedRef()));
			Test->TestTrue(TEXT("Begin fixture tail without persistence"), Manager->BeginMessageWithoutStorageForTest(SessionId, 1));
			Manager->FlushMessageChangesForTest(); SetMatchedPreviewStreaming(Page.ToSharedRef(), true);
			++Step; return false;
		}
		if (Step == 1)
		{
			Before = ReadMatchedPreviewCounters(Page.ToSharedRef());
			for (const TCHAR Character : Draft)
				FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
			for (int32 Chunk = 0; Chunk < 8; ++Chunk)
				Manager->AppendStreamingText(SessionId, 1, EACPContentBlockType::Text, Suffix);
			Manager->FlushMessageChangesForTest();
			Test->TestFalse(TEXT("Unpublished appends are not settled"), IsMatchedPreviewSettled(Page.ToSharedRef()));
			++Step; return false;
		}
		if (Step == 2)
		{
			const auto Streaming = InspectMatchedPreview(Page.ToSharedRef());
			Test->TestTrue(TEXT("Streaming preserves the final message and its single part"), Streaming.Messages.Num() == 2 && Streaming.Messages.Last().Parts.Num() == 1);
			if (Streaming.Messages.Num() != 2 || Streaming.Messages.Last().Parts.Num() != 1) { Cleanup(); return true; }
			FString Expected = Initial; for (int32 Chunk = 0; Chunk < 8; ++Chunk) Expected += Suffix;
			Test->TestEqual(TEXT("All appended source characters arrive without replacing the tail"), Streaming.Messages.Last().Parts[0].Source, Expected);
			Test->TestEqual(TEXT("Actual Slate character routing preserves Unicode draft"), Streaming.Draft, Draft);
			Test->TestTrue(TEXT("Composer retains focus while transcript updates"), Streaming.bComposerFocused);
			Test->TestTrue(TEXT("Actual revisioned append path ran"), Streaming.Counters.Document.AcceptedAppendDeltas > Before.Document.AcceptedAppendDeltas);
			Test->TestTrue(TEXT("Finish metadata does not persist a fixture message"), Manager->FinishMessageWithoutStorageForTest(SessionId, 1));
			Manager->FlushMessageChangesForTest(); SetMatchedPreviewStreaming(Page.ToSharedRef(), false);
			++Step; return false;
		}
		Test->TestEqual(TEXT("Finish preserves the unsent draft"), InspectMatchedPreview(Page.ToSharedRef()).Draft, Draft);
		StopMatchedPreview(Page.ToSharedRef());
		Test->TestFalse(TEXT("Stopped preview cannot report settled success"), IsMatchedPreviewSettled(Page.ToSharedRef()));
		Manager->AppendStreamingText(SessionId, 1, EACPContentBlockType::Text, TEXT(" late"));
		Manager->FlushMessageChangesForTest();
		Test->TestTrue(TEXT("Late owned event does not revive stopped preview"), InspectMatchedPreview(Page.ToSharedRef()).bFailed);
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		StopMatchedPreview(Page.ToSharedRef());
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Page.Reset(); Window.Reset(); Manager.Reset();
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FNativeMatchedPreviewCounters Before;
	const FString SessionId = TEXT("matched-preview-render-fixture");
	const FString Initial = TEXT("Owned initial answer café.\n");
	const FString Suffix = TEXT(" Unicode α e\x0301 append.");
	const FString Draft = TEXT("draft α é");
	double Started = FPlatformTime::Seconds();
	int32 Step = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMatchedPreviewTest, "NeoStack.NativeChat.MatchedPreview.Rendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeMatchedPreviewTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FMatchedPreviewCheck(this));
	return true;
}
}
#endif
