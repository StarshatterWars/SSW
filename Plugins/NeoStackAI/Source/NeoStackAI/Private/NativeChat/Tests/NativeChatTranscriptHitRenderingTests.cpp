// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatTranscriptHit.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/NativeChatHistorySearch.h"
#include "ACPSessionManager.h"
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

namespace
{
TSharedPtr<SWidget> FindDecorationWidget(const TSharedRef<SWidget>& Root, FName Tag, const FString& Type, int32& Budget)
{
	if (--Budget < 0 || Root->GetVisibility() == EVisibility::Collapsed) return {};
	if ((!Tag.IsNone() && Root->GetTag() == Tag) || (!Type.IsEmpty() && Root->GetTypeAsString() == Type)) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I)
		if (auto Found = FindDecorationWidget(Children->GetChildAt(I), Tag, Type, Budget)) return Found;
	return {};
}
TSharedPtr<SWidget> FindDecorationWidget(const TSharedRef<SWidget>& Root, FName Tag, const FString& Type = {})
{ int32 Budget = 8000; return FindDecorationWidget(Root, Tag, Type, Budget); }
void GatherDecorations(const TSharedRef<SWidget>& Root, TArray<TSharedPtr<SWidget>>& Found, int32& Budget)
{
	using namespace NeoStackNativeChat;
	if (--Budget < 0 || Root->GetVisibility() == EVisibility::Collapsed) return;
	if (Root->GetTag() == TEXT("NativeChat.Transcript.Hit") && IsNativeTranscriptHitActiveForTest(Root)) Found.Add(Root);
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) GatherDecorations(Children->GetChildAt(I), Found, Budget);
}
TArray<TSharedPtr<SWidget>> Decorations(const TSharedRef<SWidget>& Root)
{ TArray<TSharedPtr<SWidget>> Out; int32 Budget = 8000; GatherDecorations(Root, Out, Budget); return Out; }
bool DecorationKey(FAutomationTestBase& Test, const TSharedPtr<SWidget>& Widget, FKey Key = EKeys::Enter)
{
	if (!Test.TestTrue(TEXT("Exact search control is available and laid out"), Widget && Widget->GetVisibility().IsVisible() && Widget->IsEnabled() && Widget->GetCachedGeometry().GetLocalSize().X > 0)) return false;
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	if (!Test.TestTrue(TEXT("Exact search control receives keyboard focus"), Widget->HasKeyboardFocus())) return false;
	const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
	const bool Handled = FSlateApplication::Get().ProcessKeyDownEvent(Event);
	FSlateApplication::Get().ProcessKeyUpEvent(Event);
	return Test.TestTrue(TEXT("Search navigation key was handled"), Handled);
}
void DecorationCapture(FAutomationTestBase& Test, const TSharedRef<SWidget>& View, const TCHAR* Name)
{
	TArray<FColor> Pixels; FIntVector Size;
	if (!Test.TestTrue(TEXT("Transcript hit capture contains pixels"), FSlateApplication::Get().TakeScreenshot(View, Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	Test.TestTrue(TEXT("Transcript hit capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
}
FACPChatMessage DecorationMessage(const FString& Text, EACPContentBlockType Type = EACPContentBlockType::Text)
{
	FACPChatMessage Message; Message.MessageId = FGuid::NewGuid(); Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Part; Part.Type = Type; Part.Text = Text; Message.ContentBlocks.Add(MoveTemp(Part)); return Message;
}
struct FDecorationSavedSource
{
	FACPChatMessage Message = DecorationMessage(TEXT("Saved amberneedle context stays tied to the original message."));
	FACPChatMessage LoadedMessage = DecorationMessage(TEXT("Loaded cobaltneedle context has a distinct search target."));
	FNeoStackStoredMessagePage Page() const
	{
		FNeoStackStoredMessagePage Result; auto& Entry = Result.Messages.AddDefaulted_GetRef(); Entry.MessageIndex = 17; Entry.Message = Message;
		auto& Loaded = Result.Messages.AddDefaulted_GetRef(); Loaded.MessageIndex = 18; Loaded.Message = LoadedMessage;
		Result.NextBeforeIndex = 17; Result.NextAfterIndex = 18; return Result;
	}
	bool Search(int32 After, FNeoStackStoredSearchPage& Out) const
	{
		if (After != INDEX_NONE) return false;
		auto& Entry = Out.Messages.AddDefaulted_GetRef(); Entry.MessageIndex = 17; Entry.Message = Message;
		auto& Loaded = Out.Messages.AddDefaulted_GetRef(); Loaded.MessageIndex = 18; Loaded.Message = LoadedMessage;
		Out.RowsScanned = 2; Out.NextAfterIndex = 18; Out.bHasMore = false; return true;
	}
};
class FTranscriptHitRendering final : public IAutomationLatentCommand
{
public:
	explicit FTranscriptHitRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Manager = FACPSessionManager::CreateWithoutStorageForTest();
		Answer = DecorationMessage(TEXT("**Inspection result**\n\nThe lantern needle is already configured.\n\nThis original message stays selectable while its matching row is marked."));
		TArray<FACPChatMessage> Messages; Messages.Add(DecorationMessage(TEXT("A foldedneedle decision remains in recorded thinking."), EACPContentBlockType::Thought)); Messages.Add(Answer); OtherAnswer = DecorationMessage(TEXT("A second lantern needle appears in a different message.")); Messages.Add(OtherAnswer);
		const FString Session = TEXT("transcript-hit-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!Test->TestTrue(TEXT("Isolated manager fixture seeds without provider or store writes"), Manager->SeedSessionForTest(Session, MoveTemp(Messages)))) return;
		Preview = CreateLiveSnapshotForTest(Manager.ToSharedRef(), Session); Search = TranscriptSearchForTest(Preview.ToSharedRef());
		Scaler = SNew(SDPIScaler).DPIScale(1)[Preview.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned transcript search decoration"))).ClientSize(FVector2D(420, 640))[Scaler.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
		Test->TestFalse(TEXT("Collapsed search does not expose a visible query control"), FindDecorationWidget(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Query")).IsValid());
	}
	~FTranscriptHitRendering() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		if (!Test->TestTrue(TEXT("Transcript fixture owns its window, preview and search"), Window && Preview && Search)) return Finish();
		if (FPlatformTime::Seconds() - Started > 35)
		{ Test->AddError(FString::Printf(TEXT("Transcript hit fixture timed out at stage %d."), Stage)); DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-failure.png")); return Finish(); }
		switch (Stage)
		{
		case 0:
			if (LiveSnapshotTextForTest(Preview.ToSharedRef(), Answer.MessageId) != Answer.ContentBlocks[0].Text) return false;
			Before = PresentationStatsForTest(Preview.ToSharedRef()); OpenNativeLoadedSearch(Search.ToSharedRef());
			Query = StaticCastSharedPtr<SSearchBox>(FindDecorationWidget(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Query")));
			if (!Test->TestTrue(TEXT("Opening the actual search exposes its query before input"), Query.IsValid())) return Finish();
			Query->SetText(FText::FromString(TEXT("lantern needle"))); break;
		case 1:
			if (NativeLoadedSearchHasWorkForTest(Search.ToSharedRef())) return false;
			if (!Test->TestEqual(TEXT("Actual loaded search finds both distinct source messages"), NativeLoadedSearchCountForTest(Search.ToSharedRef()), 2) || !DecorationKey(*Test, Query)) return Finish(); break;
		case 2:
			if (!CheckTarget(1)) return false;
			if (Navigation == 0)
			{
				FirstTarget = NativeTranscriptHitMessageForTest(Decorations(Preview.ToSharedRef())[0].ToSharedRef());
				Test->TestTrue(TEXT("Reveal keeps typing focus in the query"), Query->HasKeyboardFocus());
				if (!DecorationKey(*Test, FindDecorationWidget(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Next")))) return Finish();
				++Navigation; return false;
			}
			if (Navigation == 1)
			{
				Test->TestTrue(TEXT("Actual Next accents a different matching message"), NativeTranscriptHitMessageForTest(Decorations(Preview.ToSharedRef())[0].ToSharedRef()) != FirstTarget);
				if (!DecorationKey(*Test, FindDecorationWidget(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Previous")))) return Finish();
				++Navigation; return false;
			}
			Test->TestTrue(TEXT("Actual Previous returns to the exact original target"), NativeTranscriptHitMessageForTest(Decorations(Preview.ToSharedRef())[0].ToSharedRef()) == FirstTarget);
			DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-loaded-420.png"));
			{
				const auto Hits = Decorations(Preview.ToSharedRef());
				SelectedText = StaticCastSharedPtr<SMultiLineEditableText>(FindDecorationWidget(Hits[0].ToSharedRef(), NAME_None, TEXT("SNativeMessageText")));
				if (!Test->TestTrue(TEXT("Located row exposes the actual read-only text widget"), SelectedText.IsValid())) return Finish();
				FSlateApplication::Get().SetKeyboardFocus(SelectedText); SelectedText->SelectAllText(); Selection = SelectedText->GetSelectedText().ToString();
				NativeLoadedSearchLateNavigateForTest(Search.ToSharedRef());
				Test->TestTrue(TEXT("Explicit reveal does not take focus from selected transcript text"), SelectedText->HasKeyboardFocus());
				Test->TestEqual(TEXT("Explicit reveal preserves the original user selection"), SelectedText->GetSelectedText().ToString(), Selection);
			}
			Window->Resize(FVector2D(960, 640) * Window->GetDPIScaleFactor()); break;
		case 3:
			if (Preview->GetCachedGeometry().GetLocalSize().X < 900 || !CheckTarget(1)) return false;
			DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-loaded-960.png"));
			Test->TestEqual(TEXT("Decoration does not rebuild transcript presentation"), PresentationStatsForTest(Preview.ToSharedRef()).Rebuilds, Before.Rebuilds);
			Test->TestEqual(TEXT("Loaded source remains unchanged by range decoration"), LiveSnapshotTextForTest(Preview.ToSharedRef(), Answer.MessageId), Answer.ContentBlocks[0].Text);
			Query->SetText(FText::FromString(TEXT("foldedneedle")));
			Test->TestTrue(TEXT("Typing synchronously retires the old transcript highlight"), Decorations(Preview.ToSharedRef()).IsEmpty()); break;
		case 4:
			if (NativeLoadedSearchHasWorkForTest(Search.ToSharedRef())) return false;
			if (!Test->TestEqual(TEXT("Recorded thinking is matched without expanding it"), NativeLoadedSearchCountForTest(Search.ToSharedRef()), 1) || !DecorationKey(*Test, Query)) return Finish(); break;
		case 5:
			if (!CheckTarget(0)) return false;
			DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-folded-960.png"));
			CloseNativeLoadedSearch(Search.ToSharedRef(), false); Test->TestTrue(TEXT("Close clears even the folded fallback accent"), Decorations(Preview.ToSharedRef()).IsEmpty());
			if (!BeginSaved()) return Finish(); break;
		case 6:
			if (!SavedReady()) return false;
			if (!DecorationKey(*Test, SavedList, EKeys::End)) return Finish();
			// Cancel on the same input turn before the owned page is published.
			SavedQuery->SetText(FText::FromString(TEXT("absent"))); break;
		case 7:
			if (!IsStoredHistorySettledForTest(Preview.ToSharedRef()) || !SavedReady()) return false;
			Test->TestTrue(TEXT("Late saved-page completion cannot restore a cancelled search decoration"), Decorations(Preview.ToSharedRef()).IsEmpty());
			SavedQuery->SetText(FText::FromString(TEXT("amberneedle"))); break;
		case 8:
			if (!SavedReady()) return false;
			if (!DecorationKey(*Test, SavedList, EKeys::End)) return Finish(); break;
		case 9:
			if (!IsStoredHistorySettledForTest(Preview.ToSharedRef()) || !CheckTarget(1)) return false;
			Test->TestTrue(TEXT("Saved result reveal keeps keyboard focus in the search list"), SavedList->HasKeyboardFocus());
			DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-saved-420-dpi125.png"));
			// Both surfaces coexist. Opening/changing/finishing loaded search must
			// not retire the newer saved-window target.
			OpenNativeLoadedSearch(Search.ToSharedRef()); Query->SetText(FText::FromString(TEXT("cobaltneedle")));
			Test->TestEqual(TEXT("Loaded query invalidation preserves the saved target"), Decorations(Preview.ToSharedRef()).Num(), 1); break;
		case 10:
			if (NativeLoadedSearchHasWorkForTest(Search.ToSharedRef())) return false;
			if (!CheckTarget(1)) return false;
			Test->TestEqual(TEXT("Real loaded completion leaves saved target accented"), Decorations(Preview.ToSharedRef()).Num(), 1);
			if (!Test->TestEqual(TEXT("Real loaded query finds the distinct second message"), NativeLoadedSearchCountForTest(Search.ToSharedRef()), 1)) return Finish();
			if (!DecorationKey(*Test, Query)) return Finish();
			if (!Test->TestEqual(TEXT("Actual Enter selects the current loaded result"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 0)) return Finish();
			NewRevealStarted = FPlatformTime::Seconds();
			// RequestScrollIntoView uses normal list generation. Require the newly
			// revealed row itself on a later update before attributing any loss to
			// saved-window shutdown; the old saved hint is not proof of this reveal.
			break;
		case 11:
			if (FPlatformTime::Seconds() - NewRevealStarted >= TranscriptHitSeconds)
			{ Test->AddError(TEXT("The distinct loaded target never became visible before its normal expiry.")); DecorationCapture(*Test, Preview.ToSharedRef(), TEXT("transcript-hit-loaded-before-close-failure.png")); return Finish(); }
			if (!CheckTarget(1)) return false;
			{
				const auto Hits = Decorations(Preview.ToSharedRef());
				if (NativeTranscriptHitMessageForTest(Hits[0].ToSharedRef()) != SavedSource->LoadedMessage.MessageId) return false;
				if (!Test->TestEqual(TEXT("The newly loaded target is visible before old saved close"), NativeTranscriptHitMessageForTest(Hits[0].ToSharedRef()), SavedSource->LoadedMessage.MessageId)) return Finish();
			}
			ShutdownNativeHistorySearchForOwner(Preview.Get()); // Actual old saved-window shutdown callback.
			{
				const auto Hits = Decorations(Preview.ToSharedRef());
				if (!Test->TestEqual(TEXT("Old saved window close preserves newer loaded target"), Hits.Num(), 1)) return Finish();
				Test->TestEqual(TEXT("Old saved close preserves the exact newly loaded message"), NativeTranscriptHitMessageForTest(Hits[0].ToSharedRef()), SavedSource->LoadedMessage.MessageId);
			}
			ExpiresAfter = NewRevealStarted + TranscriptHitSeconds + 0.5; break;
		case 12:
			if (FPlatformTime::Seconds() < ExpiresAfter) return false;
			Test->TestTrue(TEXT("One finite expiry clears the hint without more navigation"), Decorations(Preview.ToSharedRef()).IsEmpty());
			Test->TestTrue(TEXT("Expiry does not change search focus"), Query->HasKeyboardFocus());
			ShutdownForTest(Preview.ToSharedRef());
			NativeLoadedSearchLateNavigateForTest(Search.ToSharedRef());
			Test->TestTrue(TEXT("Retained search callback cannot redecorate a stopped preview"), Decorations(Preview.ToSharedRef()).IsEmpty()); return Finish();
		}
		++Stage; return false;
	}
private:
	bool CheckTarget(int32 ExpectedRanges)
	{
		using namespace NeoStackNativeChat;
		const auto Hits = Decorations(Preview.ToSharedRef()); if (Hits.Num() != 1) return false;
		const auto Transcript = FindDecorationWidget(Preview.ToSharedRef(), TEXT("NativeChat.Transcript")); if (!Transcript) return false;
		const auto Bounds = Hits[0]->GetCachedGeometry().GetLayoutBoundingRect(), Viewport = Transcript->GetCachedGeometry().GetLayoutBoundingRect();
		if (Bounds.Bottom <= Bounds.Top || Bounds.Top < Viewport.Top - 1 || Bounds.Bottom > Viewport.Bottom + 1) return false;
		return Test->TestEqual(TEXT("Exactly the supported literal range is highlighted on the visible target"), NativeTranscriptHitRangeCountForTest(Hits[0].ToSharedRef()), ExpectedRanges);
	}
	bool BeginSaved()
	{
		using namespace NeoStackNativeChat;
		SelectedText.Reset(); const FString Id = TEXT("owned-saved-hit-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		SwitchStoredHistoryForTest(Preview.ToSharedRef(), Id); Scaler->SetDPIScale(1.25f); Window->Resize(FVector2D(525, 800) * Window->GetDPIScaleFactor());
		const TWeakPtr<SWidget> Weak = Preview;
		SavedWindow = OpenNativeHistorySearchForTest(Id, Preview.ToSharedRef(), FNativeHistorySearchNavigate::CreateLambda([Weak, Owned = SavedSource](const FNativeHistorySearchMatch& Match)
		{ if (const auto View = Weak.Pin()) QueueSavedTranscriptSearchForTest(View.ToSharedRef(), Match, Owned->Page()); }),
			[Owned = SavedSource](const FString&, int32 After, FNeoStackStoredSearchPage& Page) { return Owned->Search(After, Page); },
			FSimpleDelegate::CreateLambda([Weak] { if (const auto View = Weak.Pin()) InvalidateTranscriptSearchForTest(View.ToSharedRef()); }));
		if (!SavedWindow) { Test->AddError(TEXT("Owned saved-search window could not open.")); return false; }
		SavedQuery = StaticCastSharedPtr<SSearchBox>(FindDecorationWidget(SavedWindow.ToSharedRef(), TEXT("NativeChat.HistorySearch.Query")));
		SavedList = FindDecorationWidget(SavedWindow.ToSharedRef(), TEXT("NativeChat.HistorySearch.List"));
		if (!Test->TestTrue(TEXT("Saved search exposes its actual query and result list before input"), SavedQuery && SavedList)) return false;
		SavedQuery->SetText(FText::FromString(TEXT("amberneedle")));
		return true;
	}
	bool SavedReady() const
	{
		if (!SavedWindow) return false;
		const auto Status = StaticCastSharedPtr<STextBlock>(FindDecorationWidget(SavedWindow.ToSharedRef(), TEXT("NativeChat.HistorySearch.Status")));
		return Status && Status->GetText().ToString().Contains(TEXT("complete"));
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (bCleaned) return; bCleaned = true;
		if (Preview) { ShutdownNativeHistorySearchForOwner(Preview.Get()); ShutdownForTest(Preview.ToSharedRef()); }
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		SavedQuery.Reset(); SavedList.Reset(); SavedWindow.Reset(); SelectedText.Reset(); Query.Reset(); Search.Reset();
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (Scaler) Scaler->SetContent(SNullWidget::NullWidget);
		Preview.Reset(); Scaler.Reset(); Window.Reset(); Manager.Reset();
		if (const auto Focus = SavedFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	FACPChatMessage Answer, OtherAnswer;
	FGuid FirstTarget;
	int32 Navigation = 0;
	NeoStackNativeChat::FTranscriptPresentationStats Before;
	TSharedPtr<SWidget> Preview, Search, SavedList;
	TSharedPtr<SDPIScaler> Scaler;
	TSharedPtr<SWindow> Window, SavedWindow;
	TSharedPtr<SSearchBox> Query, SavedQuery;
	TSharedPtr<SMultiLineEditableText> SelectedText;
	TSharedRef<FDecorationSavedSource, ESPMode::ThreadSafe> SavedSource = MakeShared<FDecorationSavedSource, ESPMode::ThreadSafe>();
	TWeakPtr<SWidget> SavedFocus;
	FString Selection;
	int32 Stage = 0;
	bool bCleaned = false;
	double Started = FPlatformTime::Seconds(), NewRevealStarted = 0, ExpiresAfter = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptHitRenderingTest, "NeoStack.NativeChat.Search.TranscriptHitRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeTranscriptHitRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!RequireNativeChatRendering(*this) || !TestTrue(TEXT("Owned native background service is available"), GetBackgroundJobs().IsRunning())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FTranscriptHitRendering(this)); return true;
}
#endif
