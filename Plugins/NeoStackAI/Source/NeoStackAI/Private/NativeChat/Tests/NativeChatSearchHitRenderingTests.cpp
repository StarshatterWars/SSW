// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatHistorySearch.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include <atomic>

namespace
{
TSharedPtr<SWidget> FindHitControl(const TSharedRef<SWidget>& Root, FName Tag, int32& Remaining)
{
	if (--Remaining < 0) return {};
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindHitControl(Children->GetChildAt(I), Tag, Remaining)) return Found;
	return {};
}
TSharedPtr<SWidget> FindHitControl(const TSharedRef<SWidget>& Root, FName Tag)
{ int32 Budget = 2000; return FindHitControl(Root, Tag, Budget); }
FString HitText(const TSharedRef<SWidget>& Root, FName Tag)
{ const auto Found = FindHitControl(Root, Tag); return Found ? StaticCastSharedPtr<STextBlock>(Found)->GetText().ToString() : FString(); }
bool HitKey(FAutomationTestBase& Test, const TSharedPtr<SWidget>& Widget, FKey Key = EKeys::Enter, bool bRequireUp = false)
{
	if (!Test.TestTrue(TEXT("Exact current search control is visible, enabled and laid out"), Widget && Widget->GetVisibility().IsVisible() && Widget->IsEnabled() && Widget->GetCachedGeometry().GetLocalSize().X > 0)) return false;
	FSlateApplication::Get().SetKeyboardFocus(Widget);
	if (!Test.TestTrue(TEXT("Exact current search control owns keyboard focus"), Widget->HasKeyboardFocus())) return false;
	const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
	const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Event), Up = FSlateApplication::Get().ProcessKeyUpEvent(Event);
	// UE editable text and list navigation handle these keys on key-down;
	// buttons must handle the release too. Semantic result assertions follow.
	return Test.TestTrue(TEXT("Native search key gesture was handled"), Down && (!bRequireUp || Up));
}
void CaptureHit(FAutomationTestBase& Test, const TSharedRef<SWidget>& View, const TCHAR* Name)
{
	TArray<FColor> Pixels; FIntVector Size;
	if (!Test.TestTrue(TEXT("Search hit capture contains rendered pixels"), FSlateApplication::Get().TakeScreenshot(View, Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
	const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name;
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	Test.TestTrue(TEXT("Search hit capture saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
}
FACPChatMessage HitMessage(FGuid Id, const FString& Text)
{
	FACPChatMessage Message; Message.MessageId = Id; Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.Text = Text; Message.ContentBlocks.Add(MoveTemp(Block)); return Message;
}

class FLoadedHitRendering final : public IAutomationLatentCommand
{
public:
	explicit FLoadedHitRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Message = HitMessage(FGuid::NewGuid(), TEXT("A needle first, then a needle target in immutable assistant text."));
		Document.UpdateMessage(Message, 1); Ids = { Message.MessageId };
		FLoadedSearchCallbacks Callbacks;
		Callbacks.Owner = [this] { return Session + FString::FromInt(Page); };
		Callbacks.SelectionOwner = [this] { return Session; };
		Callbacks.Begin = [this](FLoadedSearchCapture& Capture) { Capture.Begin(Ids); };
		Callbacks.Advance = [this](FLoadedSearchCapture& Capture) { return Capture.Advance(Document); };
		Callbacks.Reveal = [this](const FLoadedSearchMatch& Match) { ++Reveals; ScrollPosition = Match.Offset; return ELoadedSearchReveal::Visible; };
		Search = BuildNativeLoadedSearch(MoveTemp(Callbacks));
		Root = SNew(SBox).Padding(8)[Search.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned loaded-hit retention"))).ClientSize(FVector2D(320, 420))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true); OpenNativeLoadedSearch(Search.ToSharedRef());
		Input = StaticCastSharedPtr<SSearchBox>(FindHitControl(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Query")));
		Input->SetText(FText::FromString(TEXT("needle")));
	}
	~FLoadedHitRendering() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		if (FPlatformTime::Seconds() - Started > 20) { Test->AddError(FString::Printf(TEXT("Loaded selected-hit fixture timed out at %d."), Stage)); CaptureHit(*Test, Root.ToSharedRef(), TEXT("search-hit-loaded-failure.png")); Cleanup(); return true; }
		if (NativeLoadedSearchHasWorkForTest(Search.ToSharedRef())) return false;
		switch (Stage)
		{
		case 0:
			if (!Test->TestEqual(TEXT("Both original occurrences are found"), NativeLoadedSearchCountForTest(Search.ToSharedRef()), 2)) return Finish();
			if (!HitKey(*Test, Input) || !HitKey(*Test, Input)) return Finish();
			if (!Test->TestEqual(TEXT("Two explicit Enter gestures select the second occurrence"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 1)) return Finish();
			ExpectedScroll = ScrollPosition; break;
		case 1:
			Test->TestTrue(TEXT("Selected hit exposes highlighted source context"), HitText(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.SelectedContext")).Contains(TEXT("needle target")));
			CaptureHit(*Test, Root.ToSharedRef(), TEXT("search-hit-loaded-320.png"));
			Message.ContentBlocks[0].Text += TEXT(" A streamed suffix."); Document.UpdateMessage(Message, 2);
			Other = HitMessage(FGuid::NewGuid(), TEXT("A newly paged needle target precedes the selected message.")); Document.UpdateMessage(Other, 1);
			Ids = { Other.MessageId, Message.MessageId }; ++Page;
			FSlateApplication::Get().SetKeyboardFocus(Input);
			Input->SetText(FText::FromString(TEXT("needle t"))); Input->SetText(FText::FromString(TEXT("needle target")));
			Test->TestEqual(TEXT("Typing invalidates the old selected index synchronously"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), INDEX_NONE);
			break;
		case 2:
			Test->TestEqual(TEXT("Fresh results restore the same message/part/offset despite changed revision and page order"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), 1);
			Test->TestEqual(TEXT("Restoring selection does not invoke transcript Reveal"), Reveals, 2);
			Test->TestEqual(TEXT("Result arrival leaves streaming scroll position unchanged"), ScrollPosition, ExpectedScroll);
			Test->TestTrue(TEXT("Typing focus remains in its query control"), Input->HasKeyboardFocus());
			Test->TestEqual(TEXT("Search leaves the canonical assistant source untouched"), Document.GetParts(Message.MessageId)[0].Source, Message.ContentBlocks[0].Text);
			Window->Resize(FVector2D(960, 420) * Window->GetDPIScaleFactor()); break;
		case 3:
			if (Root->GetCachedGeometry().GetLocalSize().X < 900) return false;
			CaptureHit(*Test, Root.ToSharedRef(), TEXT("search-hit-loaded-960.png"));
			Session = TEXT("other-owned-session");
			if (!HitKey(*Test, FindHitControl(Search.ToSharedRef(), TEXT("NativeChat.LoadedSearch.Refresh")), EKeys::Enter, true)) return Finish(); break;
		case 4:
			Test->TestEqual(TEXT("Another session cannot inherit a selected hit even with coincident source IDs"), NativeLoadedSearchSelectionForTest(Search.ToSharedRef()), INDEX_NONE);
			Test->TestEqual(TEXT("Cross-session result publication cannot navigate"), Reveals, 2); return Finish();
		}
		++Stage; return false;
	}
private:
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (bCleaned) return; bCleaned = true;
		if (Search) ShutdownNativeLoadedSearchWidget(Search.ToSharedRef());
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (Root) Root->SetContent(SNullWidget::NullWidget);
		Input.Reset(); Search.Reset(); Root.Reset(); Window.Reset();
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	NeoStackNativeChat::FTranscriptDocument Document;
	FACPChatMessage Message, Other;
	TArray<FGuid> Ids;
	FString Session = TEXT("owned-session");
	int32 Page = 1, Stage = 0, Reveals = 0, ScrollPosition = 173, ExpectedScroll = 173;
	TSharedPtr<SWidget> Search;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SSearchBox> Input;
	TWeakPtr<SWidget> SavedFocus;
	bool bCleaned = false;
	double Started = FPlatformTime::Seconds();
};

struct FHitPageSource
{
	FGuid A = FGuid::NewGuid(), B = FGuid::NewGuid(), C = FGuid::NewGuid();
	std::atomic<int32> Version{1};
	std::atomic<bool> Hold{false}, TimedOut{false};
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	bool Read(int32 After, FNeoStackStoredSearchPage& Out)
	{
		if (After != INDEX_NONE) return false; // This owned source is one bounded page.
		const auto Add = [&](FGuid Id, int32 Index, const FString& Text) { auto& Entry = Out.Messages.AddDefaulted_GetRef(); Entry.MessageIndex = Index; Entry.Message = HitMessage(Id, Text); };
		if (Version.load() == 2) Add(C, 1, TEXT("New needle target before the selected result."));
		Add(A, 3, TEXT("First needle plain result."));
		Add(B, 7, TEXT("Selected needle target context stays tied to its original message while typing."));
		Out.RowsScanned = Out.Messages.Num(); Out.NextAfterIndex = 7; Out.bHasMore = false;
		if (Hold.exchange(false)) { Entered->Trigger(); if (!Release->Wait(5000)) { TimedOut = true; return false; } }
		return true;
	}
};
class FSavedHitRendering final : public IAutomationLatentCommand
{
public:
	explicit FSavedHitRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Parent = SNew(SBox); Host = SNew(SWindow).Title(FText::FromString(TEXT("Owned saved-hit host"))).ClientSize(FVector2D(640,500))[Parent.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Host.ToSharedRef(), true);
		Window = OpenNativeHistorySearchForTest(FGuid::NewGuid().ToString(), Parent.ToSharedRef(), FNativeHistorySearchNavigate::CreateLambda([this](const FNativeHistorySearchMatch& Match) { ++Navigations; LastId = Match.MessageId; }),
			[Owned = Source](const FString&, int32 After, FNeoStackStoredSearchPage& Page) { return Owned->Read(After, Page); });
		if (!Window) { Test->AddError(TEXT("Owned saved-hit window could not open.")); return; }
		Window->Resize(FVector2D(420,440) * Window->GetDPIScaleFactor()); View = Window->GetContent();
		Input = StaticCastSharedPtr<SSearchBox>(FindHitControl(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.Query")));
		List = StaticCastSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>>(FindHitControl(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.List")));
		Input->SetText(FText::FromString(TEXT("needle")));
	}
	~FSavedHitRendering() { Cleanup(); }
	bool Update() override
	{
		if (!Window) return Finish();
		if (Source->TimedOut || FPlatformTime::Seconds() - Started > 25)
		{ Test->AddError(FString::Printf(TEXT("Saved selected-hit fixture timed out at %d: %s"), Stage, *Status())); CaptureHit(*Test, View.ToSharedRef(), TEXT("search-hit-saved-failure.png")); return Finish(); }
		switch (Stage)
		{
		case 0:
			if (!Status().Contains(TEXT("complete"))) return false;
			if (!HitKey(*Test, List, EKeys::End)) return Finish();
			Test->TestTrue(TEXT("Real list keyboard navigation selects the original last hit"), LastId == Source->B && Navigations == 1); break;
		case 1:
			CaptureHit(*Test, View.ToSharedRef(), TEXT("search-hit-saved-420.png"));
			Source->Version = 2;
			if (!HitKey(*Test, FindHitControl(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.Refresh")), EKeys::Enter, true)) return Finish(); break;
		case 2:
			if (!Status().Contains(TEXT("complete"))) return false;
			if (!CheckSelected()) return Finish();
			Source->Hold = true; Input->SetText(FText::FromString(TEXT("needle x"))); break;
		case 3:
			if (!Source->Entered->Wait(0)) return false;
			FSlateApplication::Get().SetKeyboardFocus(Input);
			Input->SetText(FText::FromString(TEXT("needle t"))); Input->SetText(FText::FromString(TEXT("needle target")));
			Test->TestTrue(TEXT("Typing clears old decoration before any replacement result arrives"), HitText(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.SelectedContext")).IsEmpty());
			Test->TestEqual(TEXT("Typing does not navigate an old selected result"), Navigations, 1);
			Source->Release->Trigger(); break;
		case 4:
			if (!Status().Contains(TEXT("complete"))) return false;
			if (!CheckSelected()) return Finish();
			Test->TestTrue(TEXT("Fresh context matches the refined query and keeps typing focus"), HitText(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.SelectedContext")).Contains(TEXT("needle target")) && Input->HasKeyboardFocus());
			Window->Resize(FVector2D(960,440) * Window->GetDPIScaleFactor()); break;
		case 5:
			if (View->GetCachedGeometry().GetLocalSize().X < 900) return false;
			CaptureHit(*Test, View.ToSharedRef(), TEXT("search-hit-saved-960.png")); return Finish();
		}
		++Stage; return false;
	}
private:
	FString Status() const { return HitText(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.Status")); }
	bool CheckSelected()
	{
		const auto Items = List->GetSelectedItems();
		return Test->TestTrue(TEXT("Fresh list reattaches the original message/index despite changed result position"), Items.Num() == 1 && Items[0]->MessageId == Source->B && Items[0]->MessageIndex == 7)
			&& Test->TestEqual(TEXT("Direct reattachment cannot invoke navigation"), Navigations, 1);
	}
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (bCleaned) return; bCleaned = true;
		Source->Release->Trigger();
		if (Parent) ShutdownNativeHistorySearchForOwner(Parent.Get());
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		List.Reset(); Input.Reset(); View.Reset(); Window.Reset();
		if (Host) { Host->SetContent(SNullWidget::NullWidget); Host->RequestDestroyWindow(); }
		Parent.Reset(); Host.Reset();
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	const TSharedRef<FHitPageSource, ESPMode::ThreadSafe> Source = MakeShared<FHitPageSource, ESPMode::ThreadSafe>();
	TSharedPtr<SBox> Parent;
	TSharedPtr<SWindow> Host, Window;
	TSharedPtr<SWidget> View;
	TSharedPtr<SSearchBox> Input;
	TSharedPtr<SListView<TSharedPtr<NeoStackNativeChat::FNativeHistorySearchMatch>>> List;
	TWeakPtr<SWidget> SavedFocus;
	FGuid LastId;
	int32 Stage = 0, Navigations = 0;
	bool bCleaned = false;
	double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeLoadedHitRenderingTest, "NeoStack.NativeChat.Search.LoadedHitRetentionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeLoadedHitRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!RequireNativeChatRendering(*this) || !TestTrue(TEXT("Native owned worker service is available"), GetBackgroundJobs().IsRunning())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FLoadedHitRendering(this)); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSavedHitRenderingTest, "NeoStack.NativeChat.Search.SavedHitRetentionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeSavedHitRenderingTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!RequireNativeChatRendering(*this) || !TestTrue(TEXT("Native owned worker service is available"), GetBackgroundJobs().IsRunning())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FSavedHitRendering(this)); return true;
}
#endif
