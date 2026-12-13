// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "NativeChat/NativeChatHistorySearch.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SQLitePreparedStatement.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include <atomic>

struct FHistorySearchReadState
{
	struct FRead { FString Session; int32 After = INDEX_NONE; };
	FCriticalSection Lock;
	TArray<FRead> Reads;
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> HoldNext{false}, Concurrent{false}, TimedOut{false}, Destroyed{false};
	std::atomic<int32> Calls{0}, Active{0};
	std::atomic<double> FirstReadAt{0};
	void HoldPage() { Entered->Reset(); Release->Reset(); HoldNext = true; }
	TArray<FRead> Snapshot() { FScopeLock Guard(&Lock); return Reads; }
};

// Exact friend fixture: private store instance, never the project singleton.
// The page-reader capture owns this instance through cancellation and teardown.
class FNativeHistorySearchInteractionFixture
{
public:
	FNeoStackChatStore Store;
	const TSharedRef<FHistorySearchReadState, ESPMode::ThreadSafe> State = MakeShared<FHistorySearchReadState, ESPMode::ThreadSafe>();
	FString Path, SessionA, SessionB;
	FNativeHistorySearchInteractionFixture()
	{
		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / (TEXT("native-history-ui-") + Id + TEXT(".sqlite")));
		SessionA = TEXT("history-ui-a-") + Id; SessionB = TEXT("history-ui-b-") + Id;
		Store.SnapshotTestDatabasePath = Path;
	}
	~FNativeHistorySearchInteractionFixture()
	{
		Store.Shutdown();
		for (const TCHAR* Suffix : {TEXT(""), TEXT("-journal"), TEXT("-wal"), TEXT("-shm")})
			IFileManager::Get().Delete(*(Path + Suffix), false, false, true);
		State->Destroyed = true;
	}
	static FGuid MessageId(int32 Ordinal) { return FGuid(0x20260908, 0x48535243, 0x53544F52, Ordinal + 1); }
	bool Open()
	{
		if (!Store.Initialize()) return false;
		for (const FString& Id : {SessionA, SessionB})
		{
			FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("SyntheticHistorySearch"); Metadata.Title = TEXT("Isolated UI fixture");
			if (!Store.UpsertSession(Metadata)) return false;
		}
		if (!Store.Database->Execute(TEXT("BEGIN IMMEDIATE;"))) return false;
		auto Insert = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages_v2(session_id,message_index,message_json) VALUES(?1,?2,?3);"));
		if (!Insert.IsValid()) return false;
		auto Add = [&](const FString& Id, int32 Index, int32 Ordinal, const FString& Text)
		{
			FACPChatMessage Message; Message.MessageId = MessageId(Ordinal); Message.Role = EACPMessageRole::Assistant;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.Text = Text; Message.ContentBlocks.Add(MoveTemp(Block));
			const FString Json = FNeoStackChatStore::MessageToJson(Id, Message);
			const bool Ok = Insert.SetBindingValueByIndex(1, Id) && Insert.SetBindingValueByIndex(2, Index)
				&& Insert.SetBindingValueByIndex(3, Json) && Insert.Step() == ESQLitePreparedStatementStepResult::Done;
			Insert.Reset(); return Ok;
		};
		for (int32 I = 0; I < 600; ++I)
		{
			FString Text = FString::Printf(TEXT("needle message %d: saved fixture text with enough detail to wrap in a narrow search result."), I);
			if (I == 0) Text += TEXT(" stale-only");
			if (I == 599) Text += TEXT(" tail-target");
			if (!Add(SessionA, 7 + I * 3, I, Text)) return false;
		}
		if (!Add(SessionB, 99, 700, TEXT("other-session marker: the callback must retain this distinct session and message identity."))) return false;
		return Store.Database->Execute(TEXT("COMMIT;"));
	}
	bool Read(const FString& Id, int32 After, FNeoStackStoredSearchPage& Page)
	{
		if (State->Active.fetch_add(1) != 0) State->Concurrent = true;
		ON_SCOPE_EXIT { --State->Active; };
		if (State->Calls.fetch_add(1) == 0) State->FirstReadAt = FPlatformTime::Seconds();
		{ FScopeLock Guard(&State->Lock); State->Reads.Add({Id, After}); }
		const bool Ok = Store.LoadMessageSearchPage(Id, After, Page);
		if (State->HoldNext.exchange(false))
		{
			State->Entered->Trigger();
			if (!State->Release->Wait(5000)) { State->TimedOut = true; return false; }
		}
		return Ok;
	}
};

namespace NeoStackNativeChat
{
namespace
{
TSharedPtr<SWidget> SearchControl(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = SearchControl(Children->GetChildAt(I), Tag)) return Found;
	return {};
}
struct FHistoryNavigation
{
	struct FEntry { FString Owner, Session; FNativeHistorySearchMatch Match; };
	TArray<FEntry> Entries;
};
class FHistorySearchInteractionCheck : public IAutomationLatentCommand
{
public:
	FHistorySearchInteractionCheck(FAutomationTestBase* InTest, TSharedRef<FNativeHistorySearchInteractionFixture, ESPMode::ThreadSafe> InFixture,
		TSharedRef<SWindow> InHost, TSharedRef<SWindow> InOtherHost, TSharedRef<SWidget> InParentA, TSharedRef<SWidget> InParentB)
		: Test(InTest), Fixture(InFixture), State(InFixture->State), Host(InHost), OtherHost(InOtherHost), ParentA(InParentA), ParentB(InParentB), Path(InFixture->Path)
	{
		WindowA = Open(InFixture->SessionA, ParentA, TEXT("first-owner"));
		if (WindowA) ViewA = WindowA->GetContent();
	}
	~FHistorySearchInteractionCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 30) { Test->AddError(TEXT("Saved-history Slate interaction timed out.")); return Finish(); }
		if (State->TimedOut) { Test->AddError(TEXT("The owned completion gate timed out.")); return Finish(); }
		if (!WindowA) { Test->AddError(TEXT("The isolated search window did not open.")); return Finish(); }
		if (Phase == 0)
		{
			const FVector2D Actual = ViewA->GetCachedGeometry().GetLocalSize(), Target(420, 440);
			if (Actual.X <= 0) return false;
			if (!Actual.Equals(Target, 4) && !Adjusted)
			{
				// SWindow::Resize takes client size, not the outer size including chrome.
				WindowA->Resize(WindowA->GetClientSizeInScreen() + (Target - Actual) * WindowA->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
				Adjusted = true; return false;
			}
			Test->TestTrue(TEXT("Production search window reaches its narrow logical width"), FMath::IsNearlyEqual(Actual.X, 420.0, 4.0));
			Test->TestEqual(TEXT("Opening saved search starts no store read"), State->Calls.load(), 0);
			ListA = StaticCastSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>>(SearchControl(ViewA.ToSharedRef(), TEXT("NativeChat.HistorySearch.List")));
			Query(TEXT("n")); Query(TEXT("need")); LastQueryAt = FPlatformTime::Seconds(); Query(TEXT("needle"));
			Phase = 1; return false;
		}
		if (Phase == 1)
		{
			if (!Status(ViewA).Contains(TEXT("paused"))) return false;
			Test->TestTrue(TEXT("Actual worker dispatch respects the final query's 250 ms debounce"), State->FirstReadAt.load() - LastQueryAt >= 0.245);
			Test->TestTrue(TEXT("Real result quota pauses after bounded pages"), Status(ViewA).StartsWith(TEXT("512 matching messages")));
			NavigateFirst(ListA); StaleMatch = Selected(ListA);
			CheckNavigation(TEXT("first-owner"), Fixture->SessionA, 0, 7);
			const int32 Before = Navigation->Entries.Num();
			Click(ViewA, TEXT("NativeChat.HistorySearch.Continue"));
			Test->TestTrue(TEXT("Continue retains a bounded highlighted selected result outside its discarded batch"),
				StaticCastSharedPtr<STextBlock>(SearchControl(ViewA.ToSharedRef(), TEXT("NativeChat.HistorySearch.SelectedLabel")))->GetText().ToString().Contains(TEXT("earlier results"))
				&& StaticCastSharedPtr<STextBlock>(SearchControl(ViewA.ToSharedRef(), TEXT("NativeChat.HistorySearch.SelectedContext")))->GetText().ToString().Contains(TEXT("needle message 0")));
			ListA->ClearSelection(); ListA->SetSelection(StaleMatch, ESelectInfo::OnNavigation);
			Test->TestEqual(TEXT("A retired result cannot navigate after Continue clears its batch"), Navigation->Entries.Num(), Before);
			Phase = 2; return false;
		}
		if (Phase == 2)
		{
			if (!Status(ViewA).Contains(TEXT("complete"))) return false;
			Test->TestTrue(TEXT("Continue retains the seek cursor and searches the remaining rows"), Status(ViewA).StartsWith(TEXT("88 matching messages")) && Status(ViewA).Contains(TEXT("600 saved messages")));
			const auto Reads = State->Snapshot();
			Test->TestTrue(TEXT("The ninth page resumes after the original sparse index, not a list offset"), Reads.Num() == 10 && Reads[8].After == 1540 && Reads[8].Session == Fixture->SessionA);
			Test->TestTrue(TEXT("Finishing later pages does not replace the earlier selected context"),
				StaticCastSharedPtr<STextBlock>(SearchControl(ViewA.ToSharedRef(), TEXT("NativeChat.HistorySearch.SelectedContext")))->GetText().ToString().Contains(TEXT("needle message 0")));
			NavigateFirst(ListA); StaleMatch = Selected(ListA); CheckNavigation(TEXT("first-owner"), Fixture->SessionA, 512, 1543);
			Capture(); State->HoldPage(); Query(TEXT("stale-only")); Phase = 3; return false;
		}
		if (Phase == 3)
		{
			if (!State->Entered->Wait(0)) return false;
			Click(ViewA, TEXT("NativeChat.HistorySearch.Stop"));
			Test->TestTrue(TEXT("Stop immediately publishes its paused state while the read is held"), Status(ViewA).Contains(TEXT("paused")));
			const int32 Before = Navigation->Entries.Num(); ListA->ClearSelection(); ListA->SetSelection(StaleMatch, ESelectInfo::OnNavigation);
			Test->TestEqual(TEXT("A pre-query result cannot invoke navigation after cancellation"), Navigation->Entries.Num(), Before);
			Query(TEXT("tail-target")); HeldCalls = State->Calls.load(); HeldSince = Now; Phase = 4; return false;
		}
		if (Phase == 4)
		{
			if (Now - HeldSince < 0.35) return false;
			Test->TestEqual(TEXT("A newer debounced query cannot retain a second worker envelope"), State->Calls.load(), HeldCalls);
			Test->TestFalse(TEXT("No overlapping page readers were admitted"), State->Concurrent.load());
			State->Release->Trigger(); Phase = 5; return false;
		}
		if (Phase == 5)
		{
			if (!Status(ViewA).Contains(TEXT("complete"))) return false;
			Test->TestTrue(TEXT("Cancelled stale completion never replaces the newer query"), Status(ViewA).StartsWith(TEXT("1 matching messages")));
			NavigateFirst(ListA); StaleMatch = Selected(ListA); CheckNavigation(TEXT("first-owner"), Fixture->SessionA, 599, 1804);
			WindowB = Open(Fixture->SessionB, ParentB, TEXT("second-session"));
			if (!Test->TestTrue(TEXT("A second synthetic session owns a separate search window"), WindowB.IsValid() && WindowB != WindowA)) return Finish();
			ViewB = WindowB->GetContent(); Query(TEXT("other-session"), ViewB); Phase = 6; return false;
		}
		if (Phase == 6)
		{
			if (!Status(ViewB).Contains(TEXT("complete"))) return false;
			const auto ListB = StaticCastSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>>(SearchControl(ViewB.ToSharedRef(), TEXT("NativeChat.HistorySearch.List")));
			NavigateFirst(ListB); CheckNavigation(TEXT("second-session"), Fixture->SessionB, 700, 99);
			const int32 Before = Navigation->Entries.Num();
			const auto FormerWindow = WindowA;
			WindowA = Open(Fixture->SessionA, ParentB, TEXT("replacement-owner"));
			if (!Test->TestTrue(TEXT("Cross-window owner transfer retains the query in a new native child"), WindowA && WindowA != FormerWindow
				&& WindowA->GetContent() == ViewA && WindowA->GetParentWindow() == OtherHost
				&& FormerWindow->GetContent() == SNullWidget::NullWidget)) return Finish();
			ListA->ClearSelection(); ListA->SetSelection(StaleMatch, ESelectInfo::OnNavigation);
			Test->TestEqual(TEXT("Old-owner match identity cannot invoke the replacement callback"), Navigation->Entries.Num(), Before);
			ShutdownNativeHistorySearchForOwner(&ParentA.Get());
			Test->TestEqual(TEXT("Closing the former owner cannot destroy transferred or unrelated session windows"), GetNativeHistorySearchWindowsForTest().Num(), 2);
			Host->RequestDestroyWindow();
			Phase = 7; return false;
		}
		if (Phase == 7)
		{
			if (!Status(ViewA).Contains(TEXT("complete"))) return false;
			Test->TestTrue(TEXT("Closing the old native parent preserves the transferred window"), WindowA->IsVisible()
				&& !FSlateApplication::Get().IsWindowInDestroyQueue(WindowA.ToSharedRef()) && WindowA->GetParentWindow() == OtherHost);
			NavigateFirst(ListA); StaleMatch = Selected(ListA); CheckNavigation(TEXT("replacement-owner"), Fixture->SessionA, 599, 1804);
			State->HoldPage(); Query(TEXT("stale-only")); Phase = 8; return false;
		}
		if (Phase == 8)
		{
			if (!State->Entered->Wait(0)) return false;
			const int32 Before = Navigation->Entries.Num(); HeldCalls = State->Calls.load();
			ShutdownNativeHistorySearchForOwner(&ParentB.Get());
			Test->TestTrue(TEXT("Owner shutdown detaches both retained native window contents"), WindowA->GetContent() == SNullWidget::NullWidget && WindowB->GetContent() == SNullWidget::NullWidget);
			Test->TestTrue(TEXT("Owner shutdown retires the global window registry"), GetNativeHistorySearchWindowsForTest().IsEmpty());
			Query(TEXT("needle")); Click(ViewA, TEXT("NativeChat.HistorySearch.Continue")); Click(ViewA, TEXT("NativeChat.HistorySearch.Refresh"));
			Test->TestFalse(TEXT("Retained stopped controls cannot register another active timer"), ViewA->HasActiveTimers());
			ListA->ClearSelection(); ListA->SetSelection(StaleMatch, ESelectInfo::OnNavigation);
			Test->TestEqual(TEXT("Retained controls after shutdown cannot navigate"), Navigation->Entries.Num(), Before);
			ShutdownNativeHistorySearch(); // Idempotent after owner shutdown, with no user windows admitted by this fixture.
			WeakFixture = Fixture; Fixture.Reset();
			Test->TestTrue(TEXT("Outstanding page owns the isolated SQLite store after all views stop"), WeakFixture.IsValid());
			State->Release->Trigger(); HeldSince = Now; Phase = 9; return false;
		}
		if (Phase == 9)
		{
			if (!State->Destroyed || Now - HeldSince < 0.35) return false;
			Test->TestFalse(TEXT("Store lifetime ends only after the held worker retires"), WeakFixture.IsValid());
			Test->TestEqual(TEXT("Stopped query and buttons never re-admit a background read"), State->Calls.load(), HeldCalls);
			Test->TestFalse(TEXT("Temporary SQLite file is removed after its last read owner retires"), IFileManager::Get().FileExists(*Path));
			return Finish();
		}
		return false;
	}
private:
	TSharedPtr<SWindow> Open(const FString& Session, const TSharedRef<SWidget>& Parent, const FString& Owner)
	{
		return OpenNativeHistorySearchForTest(Session, Parent, FNativeHistorySearchNavigate::CreateLambda([Log = Navigation, Session, Owner](const FNativeHistorySearchMatch& Match)
		{ Log->Entries.Add({Owner, Session, Match}); }), [OwnedStore = Fixture.ToSharedRef()](const FString& Id, int32 After, FNeoStackStoredSearchPage& Page)
		{ return OwnedStore->Read(Id, After, Page); });
	}
	FString Status(const TSharedPtr<SWidget>& View) const
	{ return StaticCastSharedPtr<STextBlock>(SearchControl(View.ToSharedRef(), TEXT("NativeChat.HistorySearch.Status")))->GetText().ToString(); }
	void Query(const TCHAR* Text, TSharedPtr<SWidget> View = {})
	{ StaticCastSharedPtr<SSearchBox>(SearchControl((View ? View : ViewA).ToSharedRef(), TEXT("NativeChat.HistorySearch.Query")))->SetText(FText::FromString(Text)); }
	void Click(const TSharedPtr<SWidget>& View, FName Tag)
	{ StaticCastSharedPtr<SButton>(SearchControl(View.ToSharedRef(), Tag))->SimulateClick(); }
	void NavigateFirst(const TSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>>& List)
	{
		List->ClearSelection(); FSlateApplication::Get().SetKeyboardFocus(List);
		const FKeyEvent Home(EKeys::Home, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Home); FSlateApplication::Get().ProcessKeyUpEvent(Home);
	}
	TSharedPtr<FNativeHistorySearchMatch> Selected(const TSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>>& List)
	{ const auto Items = List->GetSelectedItems(); return Items.IsEmpty() ? TSharedPtr<FNativeHistorySearchMatch>() : Items[0]; }
	void CheckNavigation(const FString& Owner, const FString& Session, int32 Ordinal, int32 Index)
	{
		if (!Test->TestTrue(TEXT("Real list keyboard selection invokes navigation"), !Navigation->Entries.IsEmpty())) return;
		const auto& Entry = Navigation->Entries.Last();
		Test->TestTrue(TEXT("Navigation retains the current callback, session, GUID and original sparse index"), Entry.Owner == Owner && Entry.Session == Session
			&& Entry.Match.MessageId == FNativeHistorySearchInteractionFixture::MessageId(Ordinal) && Entry.Match.MessageIndex == Index);
	}
	void Capture()
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture the real narrow saved-history search"), FSlateApplication::Get().TakeScreenshot(ViewA.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString ImagePath = FPaths::ProjectSavedDir() / TEXT("NativeChat/history-search420.png");
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(ImagePath), true);
			Test->TestTrue(TEXT("Save saved-history interaction capture"), FImageUtils::SaveImageByExtension(*ImagePath, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	bool Finish()
	{ Cleanup(); return true; }
	void Cleanup()
	{
		if (bFinished) return; bFinished = true;
		State->Release->Trigger();
		ShutdownNativeHistorySearchForOwner(&ParentA.Get()); ShutdownNativeHistorySearchForOwner(&ParentB.Get());
		ListA.Reset(); ViewA.Reset(); ViewB.Reset(); Fixture.Reset();
		Host->SetContent(SNullWidget::NullWidget); Host->RequestDestroyWindow();
		OtherHost->SetContent(SNullWidget::NullWidget); OtherHost->RequestDestroyWindow();
	}
	FAutomationTestBase* Test;
	TSharedPtr<FNativeHistorySearchInteractionFixture, ESPMode::ThreadSafe> Fixture;
	TWeakPtr<FNativeHistorySearchInteractionFixture, ESPMode::ThreadSafe> WeakFixture;
	TSharedRef<FHistorySearchReadState, ESPMode::ThreadSafe> State;
	TSharedRef<SWindow> Host, OtherHost;
	TSharedRef<SWidget> ParentA, ParentB;
	FString Path;
	TSharedPtr<SWindow> WindowA, WindowB;
	TSharedPtr<SWidget> ViewA, ViewB;
	TSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>> ListA;
	TSharedPtr<FNativeHistorySearchMatch> StaleMatch;
	TSharedRef<FHistoryNavigation> Navigation = MakeShared<FHistoryNavigation>();
	int32 Phase = 0, HeldCalls = 0; bool Adjusted = false, bFinished = false;
	double Started = FPlatformTime::Seconds(), LastQueryAt = 0, HeldSince = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeHistorySearchInteractionTest, "NeoStack.NativeChat.HistorySearch.InteractionRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeHistorySearchInteractionTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate and the module-owned worker are available"), FSlateApplication::IsInitialized() && GetBackgroundJobs().IsRunning())) return false;
	if (!TestTrue(TEXT("Fixture will not reuse or shut down a user's existing search window"), GetNativeHistorySearchWindowsForTest().IsEmpty())) return false;
	const auto Fixture = MakeShared<FNativeHistorySearchInteractionFixture, ESPMode::ThreadSafe>();
	if (!TestTrue(TEXT("Initialize canonical messages in an isolated temporary SQLite store"), Fixture->Open())) return false;
	const TSharedRef<SWidget> ParentA = SNew(SBox), ParentB = SNew(SBox);
	const auto Host = SNew(SWindow).Title(FText::FromString(TEXT("First saved-history owner"))).ClientSize(FVector2D(700, 180))[ParentA];
	const auto OtherHost = SNew(SWindow).Title(FText::FromString(TEXT("Second saved-history owner"))).ClientSize(FVector2D(700, 180))[ParentB];
	FSlateApplication::Get().AddWindow(Host);
	FSlateApplication::Get().AddWindow(OtherHost);
	ADD_LATENT_AUTOMATION_COMMAND(FHistorySearchInteractionCheck(this, Fixture, Host, OtherHost, ParentA, ParentB));
	return true;
}
}
#endif
