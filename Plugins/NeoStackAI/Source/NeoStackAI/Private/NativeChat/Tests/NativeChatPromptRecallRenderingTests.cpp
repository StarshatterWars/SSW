// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "ACPSessionManager.h"
#include "ACPAttachmentManager.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#include "NativeChat/NativeChatPreview.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"

class FNativePromptRecallRenderingFixture
{
public:
	FACPSessionManager Manager;
	FString A = TEXT("recall-render-a-") + FGuid::NewGuid().ToString();
	FString B = TEXT("recall-render-b-") + FGuid::NewGuid().ToString();
	FGuid MessageId;
	FNativePromptRecallRenderingFixture()
	{
		for (const FString& Id : {A, B})
		{
			FACPActiveSession Session;
			Session.Metadata.SessionId = Id;
			Session.bIsConnected = true;
			FACPChatMessage Message;
			Message.Role = EACPMessageRole::Assistant;
			FACPContentBlock Block; Block.Text = TEXT("Isolated prompt recall fixture answer.");
			Message.ContentBlocks.Add(MoveTemp(Block));
			if (Id == A) MessageId = Message.MessageId;
			Session.Messages.Add(MoveTemp(Message));
			Manager.ActiveSessions.Add(Id, MoveTemp(Session));
			Manager.InitializeSnapshotSession(Id);
			Manager.QueueMessageChange(Id, 0);
		}
		Manager.FlushMessageChanges();
	}
};

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SMultiLineEditableText> FindRecallComposer(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeComposerText")) return StaticCastSharedRef<SMultiLineEditableText>(Widget);
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindRecallComposer(Children->GetChildAt(Index))) return Found;
	return nullptr;
}

FKeyEvent RecallKey(FKey Key, bool Shift = false, bool Control = false)
{
	return FKeyEvent(Key, FModifierKeysState(Shift, false, Control, false, false, false, false, false, false), 0, false, 0, 0);
}

class FPromptRecallRenderingCheck final : public IAutomationLatentCommand
{
public:
	explicit FPromptRecallRenderingCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Fixture = MakeShared<FNativePromptRecallRenderingFixture, ESPMode::ThreadSafe>();
		const TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> Manager(Fixture.ToSharedRef(), &Fixture->Manager);
		Page = CreateLiveSnapshotForTest(Manager, Fixture->A);
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Prompt recall test")))
			.ClientSize(FVector2D(760, 640))[Page.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}
	~FPromptRecallRenderingCheck() { Cleanup(); }

	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 15)
		{
			Test->AddError(TEXT("Prompt recall rendering exceeded its finite deadline."));
			Cleanup(); return true;
		}
		if (Now < NextStep) return false;
		if (Step == -1)
		{
			if (LiveSnapshotTextForTest(Page.ToSharedRef(), Fixture->MessageId).IsEmpty()) return false;
			Composer = FindRecallComposer(Page.ToSharedRef());
			if (!Composer) return false;
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			Seed();
			for (int32 Index = 0; Index < 100; ++Index) Wrapped += TEXT("wrapped composer words ");
			SetText(Wrapped, FTextLocation(0, Wrapped.Len() / 2));
			Step = 0; NextStep = Now + 0.25; return false;
		}
		if (Step == 0)
		{
			const int32 BeforeUp = Composer->GetCursorLocation().GetOffset();
			Test->TestFalse(TEXT("Wrapped middle visual line Up is not history recall"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up)).IsEventHandled());
			Route(EKeys::Up);
			const int32 AfterUp = Composer->GetCursorLocation().GetOffset();
			Test->TestTrue(TEXT("Actual Up moves within the wrapped logical line"), AfterUp < BeforeUp
				&& Composer->GetCursorLocation().GetLineIndex() == 0 && Composer->GetText().ToString() == Wrapped);
			Test->TestFalse(TEXT("Wrapped middle visual line Down is not history recall"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Down)).IsEventHandled());
			Route(EKeys::Down);
			Test->TestTrue(TEXT("Actual Down preserves wrapped draft and moves to a later visual line"), Composer->GetCursorLocation().GetOffset() > AfterUp
				&& Composer->GetText().ToString() == Wrapped && !NativePromptRecallParkedForTest(Page.ToSharedRef()));
			SetText(Original, FTextLocation(1, 4));
			Test->TestFalse(TEXT("Middle-line Up remains native caret navigation"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up)).IsEventHandled());
			Route(EKeys::Up);
			Test->TestEqual(TEXT("Actual Up moves caret without replacing multiline text"), Composer->GetText().ToString(), Original);
			Composer->GoTo(FTextLocation(0, 2));
			Composer->SelectText(FTextLocation(0, 0), FTextLocation(0, 2));
			Test->TestFalse(TEXT("Selection keeps Up for Slate"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up)).IsEventHandled());
			Composer->ClearSelection();
			Test->TestFalse(TEXT("Modified Up does not recall"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up, false, true)).IsEventHandled());
			Test->TestFalse(TEXT("Shift Down keeps selection navigation"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Down, true)).IsEventHandled());
			Test->TestTrue(TEXT("Real IME context starts"), SetComposerCompositionForTest(Page.ToSharedRef(), true));
			Test->TestFalse(TEXT("IME Up cannot replace the composer"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up)).IsEventHandled());
			SetComposerCompositionForTest(Page.ToSharedRef(), false);
			SetText(Original, FTextLocation(0, 0));
			Route(EKeys::Up);
			Test->TestEqual(TEXT("Routed document-start Up recalls latest prompt"), Composer->GetText().ToString(), Newest);
			Test->TestTrue(TEXT("Original draft is parked"), NativePromptRecallParkedForTest(Page.ToSharedRef()));
			Test->TestFalse(TEXT("Down on first line of multiline recall stays caret movement"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Down)).IsEventHandled());
			Composer->GoTo(FTextLocation(1, FString(TEXT("second prompt line")).Len())); Route(EKeys::Down);
			Test->TestTrue(TEXT("Down past newest restores exact text and original caret"), Composer->GetText().ToString() == Original
				&& Composer->GetCursorLocation() == FTextLocation(0, 0));
			FACPSlashCommand Command; Command.Name = TEXT("clear");
			ConfigureNativeCompletionsForTest(Page.ToSharedRef(), Fixture->A, {Command});
			Seed(); SetText(TEXT("/c"), FTextLocation(0, 2)); Route(EKeys::Up);
			Test->TestFalse(TEXT("Completion menu owns Up before history recall"), NativePromptRecallParkedForTest(Page.ToSharedRef()));
			Route(EKeys::Tab);
			Test->TestEqual(TEXT("Completion acceptance remains functional"), Composer->GetText().ToString(), FString(TEXT("/clear ")));
			SetText(Original, FTextLocation(0, 0)); Route(EKeys::Up);
			Composer->SetText(FText::FromString(Edited));
			CompleteNativePromptForTest(Page.ToSharedRef(), TEXT("{\"accepted\":false,\"error\":\"fixture rejection\"}"));
			Test->TestTrue(TEXT("Rejected send preserves edited recall and original recovery"), Composer->GetText().ToString() == Edited
				&& NativePromptRecallParkedForTest(Page.ToSharedRef()));
			CompleteNativePromptForTest(Page.ToSharedRef(), TEXT("{\"accepted\":true}"), true, true);
			Test->TestTrue(TEXT("Stale accepted receipt cannot clear another owner generation"), Composer->GetText().ToString() == Edited
				&& NativePromptRecallParkedForTest(Page.ToSharedRef()));
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), Fixture->A, true);
			++Step; NextStep = Now + 0.25; return false;
		}
		if (Step == 1)
		{
			Test->TestTrue(TEXT("Accepted same-chat resume carries edited candidate through a real selection transition"),
				Composer->GetText().ToString() == Edited && NativePromptRecallParkedForTest(Page.ToSharedRef()));
			FSlateApplication::Get().SetKeyboardFocus(Composer); Route(EKeys::Escape);
			Test->TestTrue(TEXT("Escape after resumed preparation restores original text and caret"), Composer->GetText().ToString() == Original
				&& Composer->GetCursorLocation() == FTextLocation(0, 0));
			Seed(); Route(EKeys::Up); Composer->SetText(FText::FromString(Edited));
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), Fixture->B);
			++Step; NextStep = Now + 0.25; return false;
		}
		if (Step == 2)
		{
			Test->TestFalse(TEXT("Ordinary session switch exits recall"), NativePromptRecallParkedForTest(Page.ToSharedRef()));
			SetText(TEXT("Other chat unsent"), FTextLocation(0, 4));
			SelectNativeRecallSessionForTest(Page.ToSharedRef(), Fixture->A);
			++Step; NextStep = Now + 0.25; return false;
		}
		Test->TestEqual(TEXT("Returning chat restores original draft rather than temporary recalled edit"), Composer->GetText().ToString(), Original);
		Seed(); Composer->GoTo(FTextLocation(0, 0));
		const FACPAssetReference Reference{TEXT("/Game/RecallFixture.A"), TEXT("A"), TEXT("Blueprint"), TEXT("/Script/Engine.Blueprint")};
		Test->TestTrue(TEXT("Owned fixture attachment installs"), FACPAttachmentManager::Get().AddAssetReference(Fixture->A, Reference));
		Test->TestFalse(TEXT("Existing attachments block text-only recall"), NativeComposerKeyForTest(Page.ToSharedRef(), RecallKey(EKeys::Up)).IsEventHandled());
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->A);
		FSlateApplication::Get().SetKeyboardFocus(Composer); Route(EKeys::Up);
		Composer->SetText(FText::FromString(Edited));
		const int32 Before = NativePromptRecallCountForTest(Page.ToSharedRef());
		CompleteNativePromptForTest(Page.ToSharedRef(), TEXT("{\"accepted\":true}"));
		Test->TestTrue(TEXT("Accepted text prompt clears composer and parked draft"), Composer->GetText().IsEmpty()
			&& !NativePromptRecallParkedForTest(Page.ToSharedRef()));
		Test->TestEqual(TEXT("Accepted text becomes one additional recall entry"), NativePromptRecallCountForTest(Page.ToSharedRef()), Before + 1);
		SetText(TEXT("next unsent"), FTextLocation(0, 0)); Route(EKeys::Up);
		Test->TestEqual(TEXT("Actual composer can recall edited accepted text exactly"), Composer->GetText().ToString(), Edited);
		Route(EKeys::Escape);
		Test->TestEqual(TEXT("Next unsent draft remains recoverable"), Composer->GetText().ToString(), FString(TEXT("next unsent")));
		Cleanup(); return true;
	}

private:
	void Seed() { SeedNativePromptRecallForTest(Page.ToSharedRef(), {TEXT("older prompt"), Newest}); }
	void SetText(const FString& Text, FTextLocation Caret)
	{
		Composer->SetText(FText::FromString(Text)); Composer->ClearSelection(); Composer->GoTo(Caret);
	}
	void Route(FKey Key)
	{
		FSlateApplication::Get().ProcessKeyDownEvent(RecallKey(Key));
		FSlateApplication::Get().ProcessKeyUpEvent(RecallKey(Key));
	}
	void Cleanup()
	{
		if (!Window) return;
		SetComposerCompositionForTest(Page.ToSharedRef(), false);
		ShutdownForTest(Page.ToSharedRef());
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->A);
		FACPAttachmentManager::Get().ClearAllAttachments(Fixture->B);
		Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
		Composer.Reset(); Page.Reset(); Window.Reset(); Fixture.Reset();
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativePromptRecallRenderingFixture, ESPMode::ThreadSafe> Fixture;
	TSharedPtr<SWidget> Page;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	const FString Original = TEXT("  original unsent\nsecond line \t");
	const FString Newest = TEXT("newest prompt\nsecond prompt line");
	const FString Edited = TEXT("edited recalled prompt \t");
	double Started = FPlatformTime::Seconds(), NextStep = 0;
	FString Wrapped;
	int32 Step = -1;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptRecallRenderingTest, "NeoStack.NativeChat.Composer.PromptRecallRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativePromptRecallRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FPromptRecallRenderingCheck(this));
	return true;
}
}
#endif
